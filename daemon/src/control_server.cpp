#include "control_server.h"
#include "audio_router.h"
#include "channel_layout.h"
#include "dsp_engine.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QLockFile>
#include <QMap>
#include <QSaveFile>
#include <QStandardPaths>

#include <algorithm>
#include <cmath>

#include <peacepipe/compat/Parser.h>
#include <peacepipe/dsp.h>

namespace peacepipe {
namespace {
double number(const QJsonObject &object, const QString &key, bool *ok = nullptr) {
    const QJsonValue value = object.value(key);
    if (!value.isDouble() || !std::isfinite(value.toDouble())) {
        if (ok)
            *ok = false;
        return 0.0;
    }
    if (ok)
        *ok = true;
    return value.toDouble();
}

bool uint32Number(const QJsonObject &object, const QString &key, uint32_t *result) {
    const QJsonValue value = object.value(key);
    if (!value.isDouble())
        return false;
    const double number = value.toDouble();
    if (!std::isfinite(number) || number < 0.0 || number > 4294967295.0
        || std::trunc(number) != number)
        return false;
    *result = static_cast<uint32_t>(number);
    return true;
}

bool intNumber(const QJsonObject &object, const QString &key, int *result) {
    const QJsonValue value = object.value(key);
    if (!value.isDouble())
        return false;
    const double number = value.toDouble();
    if (!std::isfinite(number) || number < -2147483648.0 || number > 2147483647.0
        || std::trunc(number) != number)
        return false;
    *result = static_cast<int>(number);
    return true;
}

QString nameArgument(const QJsonObject &request) {
    return request.value(QStringLiteral("name")).toString(
        request.value(QStringLiteral("params")).toObject().value(QStringLiteral("name")).toString());
}

bool parseBool(const QJsonValue &value, bool *ok) {
    if (value.isBool()) {
        *ok = true;
        return value.toBool();
    }
    if (value.isDouble()) {
        const int number = value.toInt();
        if (number == 0 || number == 1) {
            *ok = true;
            return number == 1;
        }
    }
    const QString text = value.toString().trimmed().toLower();
    if (text == QStringLiteral("1") || text == QStringLiteral("true")
        || text == QStringLiteral("on") || text == QStringLiteral("yes")) {
        *ok = true;
        return true;
    }
    if (text == QStringLiteral("0") || text == QStringLiteral("false")
        || text == QStringLiteral("off") || text == QStringLiteral("no")) {
        *ok = true;
        return false;
    }
    *ok = false;
    return false;
}

bool validEffectParameter(const QString &key, const QJsonValue &value, QString *error) {
    static const QSet<QString> booleanKeys{QStringLiteral("swap")};
    static const QSet<QString> arrayKeys{QStringLiteral("gainsDb"), QStringLiteral("delayMs"),
                                           QStringLiteral("invert"), QStringLiteral("matrix")};
    if (booleanKeys.contains(key)) {
        if (!value.isBool()) {
            *error = QStringLiteral("%1 must be a boolean").arg(key);
            return false;
        }
        return true;
    }
    if (arrayKeys.contains(key)) {
        if (!value.isArray()) {
            *error = QStringLiteral("%1 must be an array").arg(key);
            return false;
        }
        const QJsonArray array = value.toArray();
        if (array.size() > 64) {
            *error = QStringLiteral("%1 is too large").arg(key);
            return false;
        }
        for (const QJsonValue &entry : array) {
            if (key == QStringLiteral("invert")) {
                if (!entry.isBool()) {
                    *error = QStringLiteral("invert entries must be booleans");
                    return false;
                }
            } else if (!entry.isDouble() || !std::isfinite(entry.toDouble())) {
                *error = QStringLiteral("%1 entries must be finite numbers").arg(key);
                return false;
            }
        }
        return true;
    }
    if (!value.isDouble() || !std::isfinite(value.toDouble())) {
        *error = QStringLiteral("%1 must be a finite number").arg(key);
        return false;
    }
    const double number = value.toDouble();
    struct Range { double low; double high; };
    static const QHash<QString, Range> ranges{
        {QStringLiteral("ceilingDb"), {-60.0, 0.0}},
        {QStringLiteral("thresholdDb"), {-100.0, 20.0}},
        {QStringLiteral("ratio"), {1.0, 100.0}},
        {QStringLiteral("attackMs"), {0.01, 5000.0}},
        {QStringLiteral("releaseMs"), {0.01, 5000.0}},
        {QStringLiteral("kneeDb"), {0.0, 48.0}},
        {QStringLiteral("makeupDb"), {-24.0, 48.0}},
        {QStringLiteral("mix"), {0.0, 1.0}},
        {QStringLiteral("detectionHz"), {20.0, 20000.0}},
        {QStringLiteral("lookaheadMs"), {0.0, 50.0}},
        {QStringLiteral("width"), {0.0, 2.0}},
        {QStringLiteral("crossfeed"), {0.0, 1.0}},
        {QStringLiteral("crossfeedDelayMs"), {0.0, 20.0}},
        {QStringLiteral("bassDb"), {-24.0, 24.0}},
        {QStringLiteral("trebleDb"), {-24.0, 24.0}},
        {QStringLiteral("loudnessDb"), {0.0, 24.0}},
        {QStringLiteral("balance"), {-1.0, 1.0}},
        {QStringLiteral("reductionDb"), {0.0, 60.0}},
        {QStringLiteral("wet"), {0.0, 1.0}},
    };
    const auto it = ranges.constFind(key);
    if (it == ranges.constEnd()) {
        *error = QStringLiteral("unsupported effect parameter: %1").arg(key);
        return false;
    }
    if (number < it->low || number > it->high) {
        *error = QStringLiteral("%1 must be in %2..%3").arg(key)
                     .arg(it->low).arg(it->high);
        return false;
    }
    return true;
}
} // namespace

ControlServer::ControlServer(StateStore *store, PipeWireGraph *graph, DspEngine *engine,
                             AudioRouter *router, DspEngine *captureEngine, QObject *parent)
    : QObject(parent), m_store(store), m_graph(graph), m_engine(engine),
      m_captureEngine(captureEngine), m_router(router) {
    m_state = m_store->hasState() ? m_store->state() : EqState::flat();
    m_state.ensureEqEffect();
    if (!m_store->canSave())
        m_saveError = QStringLiteral("Both state files need repair. Changes are temporary.");
    updateResponse();
    connect(&m_recorder, &PlaybackRecorder::changed, this, &ControlServer::broadcastState);
    connect(m_graph, &PipeWireGraph::errorOccurred, this, [this](const QString &message) {
        QTextStream(stderr) << "PipeWire graph error: " << message << '\n';
        emit errorOccurred(message);
    });
    if (m_router) {
        connect(m_router, &AudioRouter::statusChanged, this, [this] {
            if (m_recorder.active())
                m_recorder.checkOutput(playbackMonitor());
        });
        const QJsonObject routing = m_state.routing;
        const QString sink = routing.value(QStringLiteral("targetSink")).toString();
        const QString source = routing.value(QStringLiteral("targetSource")).toString();
        if (!sink.isEmpty())
            m_router->setPlaybackTargetName(sink);
        if (!source.isEmpty())
            m_router->setCaptureTargetName(source);
        m_router->onTargetChanged = [this](const QString &sinkName, const QString &sourceName) {
            QJsonObject routing = m_state.routing;
            routing.insert(QStringLiteral("targetSink"), sinkName);
            routing.insert(QStringLiteral("targetSource"), sourceName);
            m_state.routing = routing;
            ++m_revision;
            m_saveTimer.start();
            broadcastState();
        };
        m_router->onDiagnostic = [this](const QString &message) {
            emit errorOccurred(QStringLiteral("Routing: %1").arg(message));
        };
    }
    m_saveTimer.setSingleShot(true);
    m_saveTimer.setInterval(250);
    connect(&m_saveTimer, &QTimer::timeout, this, &ControlServer::flush);
    m_graphStructureTimer.setSingleShot(true);
    m_graphStructureTimer.setInterval(32);
    connect(&m_graphStructureTimer, &QTimer::timeout, this,
            &ControlServer::processGraphStructure);
    m_graphParameterTimer.setSingleShot(true);
    m_graphParameterTimer.setInterval(32);
    connect(&m_graphParameterTimer, &QTimer::timeout, this,
            &ControlServer::broadcastGraphParameters);
    m_meterTimer.setInterval(33);
    connect(&m_meterTimer, &QTimer::timeout, this, &ControlServer::broadcastMeters);
    // Read the callback's clock outside the real-time thread. Device rates
    // and supported formats need not match the negotiated graph rate.
    connect(&m_rateTimer, &QTimer::timeout, this, [this] {
        bool updated = false;
        for (auto *engine : {m_engine, m_captureEngine}) {
            if (!engine)
                continue;
            const int rate = engine->clockRate();
            if (!rate || rate == engine->sampleRate())
                continue;
            engine->setSampleRate(rate);
            if (engine == m_engine)
                updateResponse();
            engine->setEqState(m_state);
            updated = true;
        }
        if (updated) {
            restoreConvolutionIrs();
            broadcastState();
        }
    });
    if (m_engine || m_captureEngine)
        m_rateTimer.start(100);
    connect(m_graph, &PipeWireGraph::graphChanged, this, [this] {
        if (m_controlEq) {
            const uint32_t id = m_graph->findNodeByName(QStringLiteral("equalizer_apo"));
            if (id != 0 && id != m_lastEqNodeId) {
                m_lastEqNodeId = id;
                applyEqToGraph();
            }
        }
    });
    connect(m_graph, &PipeWireGraph::connectedChanged, this, [this] {
        if (!m_graph->connected())
            m_recorder.checkOutput({});
        m_graphStructureTimer.start();
    });
    connect(m_graph, &PipeWireGraph::graphStructureChanged, this, [this] {
        if (!m_graphStructureTimer.isActive())
            m_graphStructureTimer.start();
    });
    connect(m_graph, &PipeWireGraph::graphNodeParametersChanged, this,
            [this](uint32_t nodeId) {
        m_pendingParameterNodes.insert(nodeId);
        if (!m_graphParameterTimer.isActive())
            m_graphParameterTimer.start();
    });
    restoreConvolutionIrs();
}

ControlServer::~ControlServer() {
    m_saveTimer.stop();
    m_graphStructureTimer.stop();
    m_graphParameterTimer.stop();
    m_meterTimer.stop();
    m_rateTimer.stop();
    if (m_router && m_listened && m_router->enabled())
        m_router->restorePhysicalDefault();
    const auto clients = m_clients;
    m_clients.clear();
    for (const Client &client : clients) {
        if (!client.socket)
            continue;
        client.socket->disconnect(this);
        client.socket->disconnectFromServer();
        delete client.socket;
    }
    m_server.close();
}

bool ControlServer::listen(const QString &path, QString *error) {
    const QFileInfo info(path);
    if (!QDir().mkpath(info.absolutePath())) {
        if (error)
            *error = QStringLiteral("cannot create socket directory");
        return false;
    }
    // Hold a lifetime lock before touching the socket path. A live daemon's
    // lock cannot be stolen, and a crashed daemon's lock is recognized as
    // stale by QLockFile's PID/host checks.
    m_instanceLock = std::make_unique<QLockFile>(path + QStringLiteral(".lock"));
    m_instanceLock->setStaleLockTime(30000);
    if (!m_instanceLock->tryLock(100)) {
        if (error)
            *error = QStringLiteral("another Peacepipe daemon is already running");
        return false;
    }
    if (QFileInfo::exists(path) && !QFile::remove(path)) {
        if (error)
            *error = QStringLiteral("cannot remove stale socket");
        m_instanceLock.reset();
        return false;
    }
    if (!m_server.listen(path)) {
        if (error)
            *error = m_server.errorString();
        m_instanceLock.reset();
        return false;
    }
    QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    connect(&m_server, &QLocalServer::newConnection, this, &ControlServer::acceptConnection);
    m_listened = true;
    return true;
}

void ControlServer::acceptConnection() {
    while (QLocalSocket *socket = m_server.nextPendingConnection()) {
        Client client;
        client.socket = socket;
        m_clients.insert(socket, client);
        connect(socket, &QLocalSocket::readyRead, this, [this, socket] { readClient(socket); });
        connect(socket, &QLocalSocket::disconnected, this, [this, socket] { removeClient(socket); });
        if (m_engine) {
            m_engine->setMeteringActive(true);
            if (!m_meterTimer.isActive())
                m_meterTimer.start();
        }
        QJsonObject hello{{QStringLiteral("event"), QStringLiteral("hello")},
                          {QStringLiteral("revision"), m_revision},
                          {QStringLiteral("state"), legacyResponse()},
                          {QStringLiteral("graph"), m_graph->snapshotJson()}};
        socket->write(QJsonDocument(hello).toJson(QJsonDocument::Compact));
        socket->write("\n");
        socket->flush();
    }
}

void ControlServer::readClient(QLocalSocket *socket) {
    auto it = m_clients.find(socket);
    if (it == m_clients.end())
        return;
    it->buffer.append(socket->readAll());
    if (it->buffer.size() > 1024 * 1024) {
        socket->disconnectFromServer();
        return;
    }
    int newline = -1;
    while ((newline = it->buffer.indexOf('\n')) >= 0) {
        const QByteArray line = it->buffer.left(newline).trimmed();
        it->buffer.remove(0, newline + 1);
        if (line.isEmpty())
            continue;
        const QJsonDocument document = QJsonDocument::fromJson(line);
        if (!document.isObject())
            continue;
        QString error;
        QJsonObject response = handleRequest(document.object(), &error);
        response.insert(QStringLiteral("id"), document.object().value(QStringLiteral("id")));
        if (!error.isEmpty()) {
            response = {{QStringLiteral("id"), document.object().value(QStringLiteral("id"))},
                        {QStringLiteral("ok"), false},
                        {QStringLiteral("error"), error}};
        }
        socket->write(QJsonDocument(response).toJson(QJsonDocument::Compact));
        socket->write("\n");
        socket->flush();
    }
}

void ControlServer::removeClient(QLocalSocket *socket) {
    m_clients.remove(socket);
    if (m_clients.isEmpty()) {
        m_meterTimer.stop();
        if (m_engine)
            m_engine->setMeteringActive(false);
    }
    socket->deleteLater();
}

QJsonObject ControlServer::handleRequest(const QJsonObject &request, QString *error) {
    QString localError;
    if (!error)
        error = &localError;
    const QString method = request.value(QStringLiteral("method")).toString();
    const QJsonObject params = request.value(QStringLiteral("params")).toObject();
    QJsonObject response;
    bool changed = false;
    bool reconcileIr = false;
    bool statePrepared = false;
    static const QStringList historyPrefixes{QStringLiteral("eq."),
                                             QStringLiteral("effects."),
                                             QStringLiteral("presets."),
                                             QStringLiteral("snapshots."),
                                             QStringLiteral("routing."),
                                             QStringLiteral("profiles."),
                                             QStringLiteral("migration."),
                                             QStringLiteral("import.")};
    bool historyMutation = false;
    for (const QString &prefix : historyPrefixes)
        if (method.startsWith(prefix))
            historyMutation = true;
    if (method == QStringLiteral("set-band") || method == QStringLiteral("set-freq")
        || method == QStringLiteral("set-q") || method == QStringLiteral("set-preamp")
        || method == QStringLiteral("set-enabled") || method == QStringLiteral("toggle")
        || method == QStringLiteral("set-prevent-clipping") || method == QStringLiteral("scale")
        || method == QStringLiteral("store") || method == QStringLiteral("recall")
        || method == QStringLiteral("set-preset") || method == QStringLiteral("save-preset")
        || method == QStringLiteral("delete-preset") || method == QStringLiteral("reset")
        || method == QStringLiteral("apply"))
        historyMutation = true;
    const QJsonObject beforeMutation = historyMutation ? m_state.toJson() : QJsonObject{};
    m_auxiliary = QJsonObject{};

    if (method == QStringLiteral("state.get") || method == QStringLiteral("get")) {
        const QJsonObject state = legacyResponse();
        if (method == QStringLiteral("get"))
            response = state;
        response.insert(QStringLiteral("state"), state);
        statePrepared = true;
    } else if (method == QStringLiteral("graph.get")) {
        response[QStringLiteral("graph")] = m_graph->snapshotJson();
        response[QStringLiteral("routing")] = routingStatus();
    } else if (method == QStringLiteral("state.set")) {
        const QString path = params.value(QStringLiteral("path")).toString();
        const QJsonValue value = params.value(QStringLiteral("value"));
        if (path == QStringLiteral("eq.preamp"))
            changed = setPreamp({{QStringLiteral("value"), value}}, error);
        else if (path == QStringLiteral("eq.enabled"))
            changed = setEnabled({{QStringLiteral("value"), value}}, error);
        else if (path == QStringLiteral("eq.preventClipping"))
            changed = setPreventClipping({{QStringLiteral("value"), value}}, error);
        else
            *error = QStringLiteral("unsupported state path: %1").arg(path);
    } else if (method == QStringLiteral("eq.setBand") || method == QStringLiteral("set-band")) {
        changed = setBand(params, error);
    } else if (method == QStringLiteral("set-freq") || method == QStringLiteral("set-q")) {
        QJsonObject band = params;
        band.insert(QStringLiteral("field"), method == QStringLiteral("set-freq")
                                                 ? QStringLiteral("freq")
                                                 : QStringLiteral("q"));
        changed = setBand(band, error);
    } else if (method == QStringLiteral("eq.setPreamp") || method == QStringLiteral("set-preamp")) {
        changed = setPreamp(params, error);
    } else if (method == QStringLiteral("eq.setEnabled") || method == QStringLiteral("set-enabled")
               || method == QStringLiteral("toggle")) {
        if (method == QStringLiteral("toggle"))
            changed = setEnabled({{QStringLiteral("value"), !m_state.enabled}}, error);
        else
            changed = setEnabled(params, error);
    } else if (method == QStringLiteral("eq.setPreventClipping")
               || method == QStringLiteral("set-prevent-clipping")) {
        changed = setPreventClipping(params, error);
    } else if (method == QStringLiteral("eq.scale") || method == QStringLiteral("scale")) {
        changed = scale(params, error);
    } else if (method == QStringLiteral("eq.storeSlot") || method == QStringLiteral("store")) {
        changed = storeSlot(params, error);
    } else if (method == QStringLiteral("eq.recallSlot") || method == QStringLiteral("recall")) {
        changed = recallSlot(params, error);
    } else if (method == QStringLiteral("eq.selectPreset") || method == QStringLiteral("set-preset")) {
        changed = setPreset(params, error);
    } else if (method == QStringLiteral("eq.savePreset") || method == QStringLiteral("save-preset")) {
        changed = savePreset(params, error);
    } else if (method == QStringLiteral("eq.deletePreset") || method == QStringLiteral("delete-preset")) {
        changed = deletePreset(params, error);
    } else if (method == QStringLiteral("eq.reset") || method == QStringLiteral("reset")) {
        changed = reset(params, error);
    } else if (method == QStringLiteral("eq.apply") || method == QStringLiteral("apply")) {
        applyCurrentState();
        changed = false;
    } else if (method == QStringLiteral("mixer.setVolume")) {
        uint32_t node = 0;
        bool nodeOk = uint32Number(params, QStringLiteral("node"), &node);
        bool valueOk = false;
        const double volume = number(params, QStringLiteral("value"), &valueOk);
        if (!nodeOk || !valueOk || !m_graph->setNodeVolume(node, volume))
            *error = QStringLiteral("Cannot set volume on this device.");
    } else if (method == QStringLiteral("mixer.setChannelVolumes")) {
        bool ok = true;
        uint32_t node = 0;
        const bool nodeOk = uint32Number(params, QStringLiteral("node"), &node);
        const QJsonArray values = params.value(QStringLiteral("values")).toArray();
        QVector<double> volumes;
        for (const QJsonValue &value : values) {
            if (!value.isDouble() || !std::isfinite(value.toDouble())) {
                ok = false;
                break;
            }
            volumes.append(value.toDouble());
        }
        if (!nodeOk || !ok || !m_graph->setNodeChannelVolumes(node, volumes))
            *error = QStringLiteral("Cannot set channel volumes on this device.");
    } else if (method == QStringLiteral("mixer.setMute")) {
        uint32_t node = 0;
        bool ok = false;
        const bool muted = parseBool(params.value("muted"), &ok);
        if (!ok || !uint32Number(params, QStringLiteral("node"), &node)
            || !m_graph->setNodeMute(node, muted))
            *error = QStringLiteral("Cannot set mute on this device.");
    } else if (method == QStringLiteral("routing.setEnabled")) {
        bool ok = false;
        const bool enabled = parseBool(params.value(QStringLiteral("enabled")), &ok);
        if (!m_router || !m_engine)
            *error = QStringLiteral("Start peacepiped with --dsp-engine for managed routing");
        else if (!ok)
            *error = QStringLiteral("invalid routing state");
        else {
            if (enabled && m_router->enabled())
                m_router->reconcile();
            else
                m_router->setEnabled(enabled);
            broadcastState();
            response[QStringLiteral("routing")] = routingStatus();
        }
    } else if (method == QStringLiteral("routing.status")) {
        response[QStringLiteral("routing")] = routingStatus();
    } else if (method == QStringLiteral("routing.setTargetSink")
               || method == QStringLiteral("routing.setTargetSource")) {
        uint32_t node = 0;
        const bool nodeOk = uint32Number(params, QStringLiteral("node"), &node);
        const bool playback = method == QStringLiteral("routing.setTargetSink");
        const auto target = m_graph->nodes().value(node);
        if (!m_router || !m_engine)
            *error = QStringLiteral("Start peacepiped with --dsp-engine for managed routing");
        else if (!nodeOk || !m_graph->connected() || !target.canRoute(playback))
            *error = QStringLiteral("invalid target node");
        else if (playback)
            m_router->setPlaybackTargetName(target.name);
        else
            m_router->setCaptureTargetName(target.name);
    } else if (method == QStringLiteral("mixer.setDefaultSink")
               || method == QStringLiteral("mixer.setDefaultSource")) {
        uint32_t node = 0;
        if (!uint32Number(params, QStringLiteral("node"), &node))
            *error = QStringLiteral("invalid node");
        else
            selectDefault(node, method == QStringLiteral("mixer.setDefaultSink"), error);
    } else if (method == QStringLiteral("mixer.moveStream")) {
        uint32_t node = 0, target = 0;
        if (!uint32Number(params, QStringLiteral("node"), &node)
            || !uint32Number(params, QStringLiteral("target"), &target)
            || !m_graph->connected() || !m_graph->moveStream(node, target))
            *error = QStringLiteral("Cannot move stream to the selected device.");
    } else if (method == QStringLiteral("eq.addBand")) {
        changed = addBand(params, error);
    } else if (method == QStringLiteral("eq.removeBand")) {
        changed = removeBand(params, error);
    } else if (method == QStringLiteral("eq.setLayout") || method == QStringLiteral("eq.layout")) {
        changed = setBandLayout(params, error);
    } else if (method == QStringLiteral("eq.setBands")) {
        changed = setBands(params, error);
    } else if (method == QStringLiteral("eq.setHeadroomMode")) {
        changed = setHeadroomMode(params, error);
    } else if (method == QStringLiteral("eq.undo")) {
        changed = undo(error);
        reconcileIr = changed;
        historyMutation = false;
    } else if (method == QStringLiteral("eq.redo")) {
        changed = redo(error);
        reconcileIr = changed;
        historyMutation = false;
    } else if (method == QStringLiteral("effects.list")) {
        response[QStringLiteral("effects")] = m_state.toJson().value(QStringLiteral("effects"));
        QJsonArray effective;
        const QVector<Effect> effectiveEffects = m_state.effectiveEffects();
        for (const Effect &effect : effectiveEffects)
            effective.append(effect.toJson());
        response[QStringLiteral("effectiveEffects")] = effective;
    } else if (method == QStringLiteral("effects.add")) {
        changed = addEffect(params, error);
        reconcileIr = changed;
    } else if (method == QStringLiteral("effects.remove")) {
        changed = removeEffect(params, error);
        // Removing any effect can shift a convolution into another slot.
        reconcileIr = changed;
    } else if (method == QStringLiteral("effects.move")) {
        changed = moveEffect(params, error);
        // Reordering is precisely when positional IR slots must follow the
        // effect that owns them.
        reconcileIr = changed;
    } else if (method == QStringLiteral("effects.setEnabled")) {
        const QString effectId = params.value(QStringLiteral("id")).toString();
        bool isConvolution = false;
        for (const Effect &effect : m_state.effects)
            if (effect.id == effectId && effect.type == QStringLiteral("convolution"))
                isConvolution = true;
        changed = setEffectEnabled(params, error);
        reconcileIr = changed && isConvolution;
    } else if (method == QStringLiteral("effects.setParam")) {
        changed = setEffectParam(params, error);
    } else if (method == QStringLiteral("effects.setParams")) {
        changed = setEffectParams(params, error);
    } else if (method == QStringLiteral("effects.setConvolutionIr")
               || method == QStringLiteral("effects.setConvolutionIR")) {
        changed = setConvolutionIr(params, error);
    } else if (method == QStringLiteral("snapshots.list")) {
        response[QStringLiteral("snapshots")] = m_state.snapshots;
    } else if (method == QStringLiteral("snapshots.save")) {
        changed = saveSnapshot(params, error);
    } else if (method == QStringLiteral("snapshots.recall")) {
        changed = recallSnapshot(params, error);
        reconcileIr = changed;
    } else if (method == QStringLiteral("snapshots.delete")) {
        changed = deleteSnapshot(params, error);
    } else if (method == QStringLiteral("presets.favorite")) {
        changed = setPresetFavorite(params, error);
    } else if (method == QStringLiteral("presets.setTags")) {
        changed = setPresetTags(params, error);
    } else if (method == QStringLiteral("presets.search")) {
        const QString query = params.value(QStringLiteral("query")).toString().toLower();
        const QString tag = params.value(QStringLiteral("tag")).toString().toLower();
        QJsonArray results;
        const QJsonArray names = m_state.legacyPresetNames();
        for (const QJsonValue &value : names) {
            const QString name = value.toString();
            const QJsonObject meta = m_state.presetMetadata.value(name).toObject();
            const QJsonArray tags = meta.value(QStringLiteral("tags")).toArray();
            QStringList tagStrings;
            for (const QJsonValue &tagValue : tags)
                tagStrings.append(tagValue.toString().toLower());
            if ((!query.isEmpty() && !name.toLower().contains(query)) || (!tag.isEmpty() && !tagStrings.contains(tag)))
                continue;
            results.append(QJsonObject{{QStringLiteral("name"), name},
                                       {QStringLiteral("favorite"), meta.value(QStringLiteral("favorite")).toBool()},
                                       {QStringLiteral("tags"), tags}});
        }
        response[QStringLiteral("presets")] = results;
    } else if (method == QStringLiteral("migration.peaceAutomation")) {
        changed = importPeaceAutomation(params, error);
        reconcileIr = changed;
    } else if (method == QStringLiteral("import.file") || method == QStringLiteral("import.text")) {
        changed = importFile(params, error);
        reconcileIr = changed;
    } else if (method == QStringLiteral("migration.easyEffects")) {
        changed = importEasyEffects(params, error);
        reconcileIr = changed;
    } else if (method == QStringLiteral("export.apo") || method == QStringLiteral("export.equalizerApo")) {
        changed = exportApo(params, error);
    } else if (method == QStringLiteral("routing.setIntent")) {
        changed = setRoutingIntent(params, error);
    } else if (method == QStringLiteral("profiles.setAutoProfiles")) {
        changed = setRoutingIntent({{"intent", QJsonObject{{"autoProfiles", params.value("rules")}}}},
                                   error);
    } else if (method == QStringLiteral("routing.connect")) {
        uint32_t outputNode = 0;
        uint32_t inputNode = 0;
        const bool outputOk = uint32Number(params, QStringLiteral("outputNode"), &outputNode);
        const bool inputOk = uint32Number(params, QStringLiteral("inputNode"), &inputNode);
        const bool exclusive = params.value(QStringLiteral("exclusive")).toBool();
        const bool pin = params.value(QStringLiteral("pin")).toBool();
        const bool active = params.value(QStringLiteral("active")).toBool(true);
        if (!outputOk || !inputOk)
            *error = QStringLiteral("invalid routing nodes");
        else {
            if (exclusive) {
                const auto existing = m_graph->links();
                bool foreign = false;
                for (const GraphLink &link : existing) {
                    if (link.inputNode == inputNode && !link.peacepipeOwned)
                        foreign = true;
                }
                if (foreign) {
                    *error = QStringLiteral("exclusive routing would destroy a foreign link");
                    return {};
                }
                for (const GraphLink &link : existing) {
                    if (link.inputNode == inputNode && link.peacepipeOwned)
                        m_graph->destroyLink(link.id, true);
                }
            }
            QString linkError;
            const uint32_t link = m_graph->createLink(
                outputNode, inputNode,
                params.value(QStringLiteral("outputPort")).toString(),
                params.value(QStringLiteral("inputPort")).toString(), true, &linkError,
                !active);
            if (link == 0)
                *error = linkError;
            else {
                response[QStringLiteral("link")] = static_cast<qint64>(link);
                if (pin) {
                    const GraphNode output = m_graph->nodes().value(outputNode);
                    const GraphNode input = m_graph->nodes().value(inputNode);
                    QJsonObject routing = m_state.routing;
                    QJsonArray links = routing.value(QStringLiteral("links")).toArray();
                    if (links.size() >= 512) {
                        *error = QStringLiteral("routing link intent limit reached");
                        return {};
                    }
                    QJsonObject intent{{QStringLiteral("outputName"), output.name},
                                       {QStringLiteral("inputName"), input.name},
                                       {QStringLiteral("outputPort"),
                                        params.value(QStringLiteral("outputPort")).toString()},
                                       {QStringLiteral("inputPort"),
                                        params.value(QStringLiteral("inputPort")).toString()},
                                       {QStringLiteral("pin"), true},
                                       {QStringLiteral("active"), active}};
                    links.append(intent);
                    routing.insert(QStringLiteral("links"), links);
                    m_state.routing = routing;
                    changed = true;
                }
            }
        }
    } else if (method == QStringLiteral("routing.disconnect")) {
        uint32_t link = 0;
        const bool linkOk = uint32Number(params, QStringLiteral("link"), &link);
        const GraphLink removed = m_graph->links().value(link);
        QString linkError;
        if (!linkOk || !m_graph->destroyLink(link, true, &linkError)) {
            *error = linkOk ? linkError : QStringLiteral("invalid link");
        } else {
            const QString outputName = m_graph->nodes().value(removed.outputNode).name;
            const QString inputName = m_graph->nodes().value(removed.inputNode).name;
            const QString outputPort = m_graph->ports().value(removed.outputPort).name;
            const QString inputPort = m_graph->ports().value(removed.inputPort).name;
            QJsonObject routing = m_state.routing;
            const QJsonArray links = routing.value(QStringLiteral("links")).toArray();
            QJsonArray kept;
            for (const QJsonValue &value : links) {
                const QJsonObject intent = value.toObject();
                const bool matches = intent.value(QStringLiteral("outputName")).toString() == outputName
                    && intent.value(QStringLiteral("inputName")).toString() == inputName
                    && (intent.value(QStringLiteral("outputPort")).toString().isEmpty()
                        || intent.value(QStringLiteral("outputPort")).toString() == outputPort)
                    && (intent.value(QStringLiteral("inputPort")).toString().isEmpty()
                        || intent.value(QStringLiteral("inputPort")).toString() == inputPort);
                if (!matches)
                    kept.append(value);
            }
            routing.insert(QStringLiteral("links"), kept);
            m_state.routing = routing;
            changed = true;
        }
    } else if (method == QStringLiteral("routing.disconnectNode")) {
        uint32_t node = 0;
        if (uint32Number(params, QStringLiteral("node"), &node)) {
            response[QStringLiteral("removed")] = m_graph->destroyPeacepipeLinks(node);
            const QString name = m_graph->nodes().value(node).name;
            QJsonObject routing = m_state.routing;
            const QJsonArray links = routing.value(QStringLiteral("links")).toArray();
            QJsonArray kept;
            for (const QJsonValue &value : links) {
                const QJsonObject intent = value.toObject();
                if (intent.value(QStringLiteral("outputName")).toString() != name
                    && intent.value(QStringLiteral("inputName")).toString() != name)
                    kept.append(value);
            }
            routing.insert(QStringLiteral("links"), kept);
            m_state.routing = routing;
            changed = true;
        } else {
            *error = QStringLiteral("invalid node");
        }
    } else if (method == QStringLiteral("routing.createVirtualSink")
               || method == QStringLiteral("routing.createVirtualSource")) {
        const QString name = params.value(QStringLiteral("name")).toString();
        const QString description = params.value(QStringLiteral("description")).toString(name);
        const int channels = std::clamp(params.value(QStringLiteral("channels")).toInt(2), 1, 8);
        if (name.isEmpty() || !name.startsWith(QStringLiteral("peacepipe.user."))) {
            *error = QStringLiteral("virtual node names must start with peacepipe.user.");
        } else {
            QString createError;
            const uint32_t node = method.endsWith(QStringLiteral("Sink"))
                ? m_graph->createVirtualSink(name, description, channels, &createError)
                : m_graph->createVirtualSource(name, description, channels, &createError);
            if (!createError.isEmpty())
                *error = createError;
            else {
                response[QStringLiteral("node")] = static_cast<qint64>(node);
                QJsonObject routing = m_state.routing;
                QJsonArray virtualNodes = routing.value(QStringLiteral("virtualNodes")).toArray();
                if (virtualNodes.size() >= 64) {
                    *error = QStringLiteral("virtual node intent limit reached");
                    return {};
                }
                bool exists = false;
                for (const QJsonValue &value : virtualNodes)
                    if (value.toObject().value(QStringLiteral("name")).toString() == name)
                        exists = true;
                if (!exists) {
                    virtualNodes.append(QJsonObject{{QStringLiteral("name"), name},
                                                    {QStringLiteral("description"), description},
                                                    {QStringLiteral("channels"), channels},
                                                    {QStringLiteral("source"),
                                                     method.endsWith(QStringLiteral("Source"))}});
                    routing.insert(QStringLiteral("virtualNodes"), virtualNodes);
                    m_state.routing = routing;
                    changed = true;
                }
            }
        }
    } else if (method == QStringLiteral("routing.destroyVirtual")) {
        uint32_t node = 0;
        const bool nodeOk = uint32Number(params, QStringLiteral("node"), &node);
        const QString name = m_graph->nodes().value(node).name;
        if (name == QStringLiteral("peacepipe.sink") || name == QStringLiteral("peacepipe.source"))
            *error = QStringLiteral("the managed routing nodes cannot be destroyed while routing is active");
        else if (!name.startsWith(QStringLiteral("peacepipe.user.")))
            *error = QStringLiteral("only Peacepipe-owned virtual nodes can be destroyed");
        else {
            QString destroyError;
            if (!nodeOk || !m_graph->destroyVirtualNode(node, &destroyError))
                *error = nodeOk ? destroyError : QStringLiteral("invalid node");
            else {
                QJsonObject routing = m_state.routing;
                QJsonArray virtualNodes = routing.value(QStringLiteral("virtualNodes")).toArray();
                QJsonArray kept;
                for (const QJsonValue &value : virtualNodes)
                    if (value.toObject().value(QStringLiteral("name")).toString() != name)
                        kept.append(value);
                routing.insert(QStringLiteral("virtualNodes"), kept);
                m_state.routing = routing;
                changed = true;
            }
        }
    } else if (method == QStringLiteral("devices.setProfile")) {
        uint32_t device = 0;
        int index = 0;
        const bool deviceOk = uint32Number(params, QStringLiteral("device"), &device);
        const bool indexOk = intNumber(params, QStringLiteral("index"), &index);
        const bool save = params.value(QStringLiteral("save")).toBool(true);
        QString deviceError;
        if (!deviceOk || !indexOk
            || !m_graph->setDeviceProfile(device, index, save, &deviceError))
            *error = (deviceOk && indexOk) ? deviceError : QStringLiteral("invalid device/profile");
    } else if (method == QStringLiteral("devices.setRoute")) {
        uint32_t device = 0;
        int index = 0;
        const bool deviceOk = uint32Number(params, QStringLiteral("device"), &device);
        const bool indexOk = intNumber(params, QStringLiteral("index"), &index);
        const bool save = params.value(QStringLiteral("save")).toBool(true);
        const QString direction = params.value(QStringLiteral("direction")).toString(QStringLiteral("output"));
        QString deviceError;
        uint32_t node = 0;
        if (!deviceOk || !indexOk || (params.contains("node") && !uint32Number(params, "node", &node)))
            *error = QStringLiteral("invalid device/route");
        else if (!m_graph->setDeviceRoute(device, index, direction, save, &deviceError, node))
            *error = deviceError;
        else if (node && direction == "output" && params.value("selectOutput").toBool())
            selectDefault(node, true, error);
    } else if (method == "recording.start") {
        const auto folder = QUrl(params.value("folder").toString(
            m_state.settings.value("recordingFolder").toString()));
        if (m_recorder.start(folder, playbackMonitor(), m_engine ? m_engine->sampleRate() : 48000, error)) {
            const QString url = folder.toString(QUrl::FullyEncoded);
            if (m_state.settings.value("recordingFolder").toString() != url) {
                m_state.settings.insert("recordingFolder", url);
                ++m_revision;
                m_saveTimer.start();
            }
            broadcastState();
        }
    } else if (method == "recording.stop") {
        m_recorder.stop();
        broadcastState();
    } else if (method == QStringLiteral("settings.setMode")) {
        const auto mode = params.value(QStringLiteral("mode")).toString();
        if (mode != QStringLiteral("normal") && mode != QStringLiteral("advanced")) {
            *error = QStringLiteral("mode must be normal or advanced");
        } else if (m_state.settings.value(QStringLiteral("mode")).toString() != mode) {
            // A view change is shared and persisted, but never enters EQ
            // history or republishes coefficients to the audio thread.
            m_state.settings.insert(QStringLiteral("mode"), mode);
            ++m_revision;
            m_saveTimer.start();
            broadcastState();
            emit stateChanged();
        }
    } else if (method == QStringLiteral("settings.setClock")) {
        int rate = 0, quantum = 0, minQuantum = 0, maxQuantum = 0;
        bool clockOk = true;
        if (params.contains(QStringLiteral("rate")))
            clockOk = intNumber(params, QStringLiteral("rate"), &rate) && rate >= 8000 && rate <= 768000;
        if (params.contains(QStringLiteral("quantum")))
            clockOk = intNumber(params, QStringLiteral("quantum"), &quantum)
                      && quantum >= 0 && quantum <= 65536 && clockOk;
        if (params.contains(QStringLiteral("minQuantum")))
            clockOk = intNumber(params, QStringLiteral("minQuantum"), &minQuantum)
                      && minQuantum >= 0 && minQuantum <= 65536 && clockOk;
        if (params.contains(QStringLiteral("maxQuantum")))
            clockOk = intNumber(params, QStringLiteral("maxQuantum"), &maxQuantum)
                      && maxQuantum >= 0 && maxQuantum <= 65536 && clockOk;
        QString clockError;
        if (!clockOk) {
            *error = QStringLiteral("invalid clock settings");
        } else if (!m_graph->setClockSettings(rate, quantum, minQuantum, maxQuantum, &clockError)) {
            *error = clockError;
        } else {
            QJsonObject settings = m_state.settings;
            if (rate > 0) settings.insert(QStringLiteral("rate"), rate);
            if (quantum > 0) settings.insert(QStringLiteral("quantum"), quantum);
            if (minQuantum > 0) settings.insert(QStringLiteral("minQuantum"), minQuantum);
            if (maxQuantum > 0) settings.insert(QStringLiteral("maxQuantum"), maxQuantum);
            m_state.settings = settings;
            changed = true;
        }
    } else if (method == QStringLiteral("node.setLatency")) {
        uint32_t node = 0;
        int latencyNs = 0;
        const bool nodeOk = uint32Number(params, QStringLiteral("node"), &node);
        const bool latencyOk = intNumber(params, QStringLiteral("ns"), &latencyNs);
        const QString name = m_graph->nodes().value(node).name;
        QString latencyError;
        if (!nodeOk || !latencyOk
            || !m_graph->setNodeLatencyNs(node, latencyNs, &latencyError)) {
            *error = (nodeOk && latencyOk) ? latencyError : QStringLiteral("invalid node latency");
        } else {
            QJsonObject settings = m_state.settings;
            QJsonObject latencies = settings.value(QStringLiteral("nodeLatency")).toObject();
            latencies.insert(name, latencyNs);
            settings.insert(QStringLiteral("nodeLatency"), latencies);
            m_state.settings = settings;
            changed = true;
        }
    } else if (method == QStringLiteral("ping")) {
        response[QStringLiteral("pong")] = true;
    } else if (method == QStringLiteral("mixer.resetMeters")) {
        if (m_engine)
            m_engine->resetMeters();
        response[QStringLiteral("ok")] = true;
    } else if (method == QStringLiteral("daemon.shutdown")) {
        response[QStringLiteral("stopping")] = true;
        QTimer::singleShot(0, QCoreApplication::instance(), &QCoreApplication::quit);
    } else {
        *error = QStringLiteral("unknown method: %1").arg(method);
        return {};
    }

    if (changed) {
        const ValidationResult validation = m_state.validate();
        const QByteArray serialized = QJsonDocument(m_state.toJson()).toJson(QJsonDocument::Compact);
        if (!validation.ok || serialized.size() > 4 * 1024 * 1024) {
            if (!beforeMutation.isEmpty()) {
                m_state = EqState::fromJson(beforeMutation);
                updateResponse();
            }
            *error = !validation.ok ? validation.errors.join(QStringLiteral("; "))
                                    : QStringLiteral("state exceeds the 4 MiB limit");
            changed = false;
            reconcileIr = false;
        } else {
            if (historyMutation)
                rememberForUndo(beforeMutation);
            commit();
            if (reconcileIr)
                restoreConvolutionIrs();
        }
    }
    if (changed && (method.startsWith(QStringLiteral("routing."))
                    || method.startsWith(QStringLiteral("profiles."))
                    || method.startsWith(QStringLiteral("migration."))
                    || method.startsWith(QStringLiteral("import.")))) {
        if (!m_graphStructureTimer.isActive())
            m_graphStructureTimer.start();
    }
    for (auto it = m_auxiliary.constBegin(); it != m_auxiliary.constEnd(); ++it)
        response.insert(it.key(), it.value());
    if (!statePrepared) {
        const QJsonObject state = legacyResponse();
        if (response.isEmpty())
            response = state;
        response.insert(QStringLiteral("state"), state);
    }
    if (method == QStringLiteral("get")
        || (method == QStringLiteral("state.get")
            && params.value(QStringLiteral("includeGraph")).toBool(false))) {
        response.insert(QStringLiteral("graph"), m_graph->snapshotJson());
        response.insert(QStringLiteral("routing"), routingStatus());
    }
    response.insert(QStringLiteral("ok"), error->isEmpty());
    response.insert(QStringLiteral("revision"), m_revision);
    return response;
}

QJsonObject ControlServer::legacyResponse() {
    QJsonObject object = m_state.toLegacyJson();
    object.insert(QStringLiteral("connected"), m_graph->connected());
    object.insert(QStringLiteral("sampleRate"), m_engine ? m_engine->sampleRate()
                                                         : m_graph->activeSampleRate());
    object.insert(QStringLiteral("responseDb"), m_response);
    const int channels = m_engine ? m_engine->channels() : 2;
    QJsonArray positions, indices;
    for (const auto &position : channelLayout(channels)) {
        indices.append(speakerIndex(channels, positions.size()));
        positions.append(QString::fromLatin1(position));
    }
    object.insert(QStringLiteral("channelPositions"), positions);
    object.insert(QStringLiteral("channelIndices"), indices);
    object.insert(QStringLiteral("recording"), m_recorder.status());
    if (m_store->inRecovery())
        object.insert(QStringLiteral("recovery"), true);
    if (!m_saveError.isEmpty())
        object.insert(QStringLiteral("saveError"), m_saveError);
    object.insert(QStringLiteral("controlEq"), m_controlEq);
    object.insert(QStringLiteral("engine"), m_engine
                                                 ? QStringLiteral("dsp")
                                                 : m_controlEq ? QStringLiteral("filter-chain")
                                                               : QStringLiteral("standby"));
    object.insert(QStringLiteral("revision"), m_revision);
    object.insert(QStringLiteral("schemaVersion"), kStateSchemaVersion);
    if (m_engine) {
        object.insert(QStringLiteral("meters"), meterData());
        object.insert(QStringLiteral("spectrum"), spectrumData());
    }
    if (m_captureEngine) {
        QJsonArray captureMeters;
        for (int channel = 0; channel < m_captureEngine->channels(); ++channel)
            captureMeters.append(QJsonObject{{QStringLiteral("peak"), m_captureEngine->peak(channel)},
                                             {QStringLiteral("clipped"), m_captureEngine->clipped(channel)}});
        object.insert(QStringLiteral("captureMeters"), captureMeters);
    }
    object.insert(QStringLiteral("routing"), routingStatus());
    return object;
}

void ControlServer::selectDefault(uint32_t node, bool playback, QString *error) {
    const auto target = m_graph->nodes().value(node);
    if (!m_graph->connected() || !target.canRoute(playback)) {
        *error = playback ? QStringLiteral("invalid target sink") : QStringLiteral("invalid target source");
        return;
    }
    const bool managed = m_router && m_engine;
    if ((!managed || !m_router->enabled()) && !m_graph->setDefaultNode(node, playback)) {
        *error = QStringLiteral("Cannot set PipeWire default. Check WirePlumber.");
        return;
    }
    // Preserve a direct-mode selection for the next time processing starts.
    if (managed) {
        if (playback)
            m_router->setPlaybackTargetName(target.name);
        else
            m_router->setCaptureTargetName(target.name);
    }
}

QString ControlServer::playbackMonitor() const {
    if (!m_graph->connected() || !m_router || !m_router->enabled()
        || !m_router->statusJson().value("playbackReady").toBool())
        return {};
    const auto node = m_graph->nodes().value(m_router->playbackTargetId());
    if (!node.isSink || node.isStream || m_graph->nodePorts(node.id, "out").isEmpty())
        return {};
    return node.serial;
}

QJsonObject ControlServer::routingStatus() const {
    QJsonObject status = m_router ? m_router->statusJson()
        : QJsonObject{{"enabled", false}, {"diagnostics", QJsonArray{"Start the managed audio service"}}};
    // Keep saved rules in the view alongside the live graph. Otherwise adding
    // a second rule replaces the first because the client always sees [].
    status.insert("autoProfiles", m_state.routing.value("autoProfiles").toArray());
    return status;
}

QJsonArray ControlServer::meterData() const {
    QJsonArray meters;
    if (!m_engine)
        return meters;
    for (int channel = 0; channel < m_engine->channels(); ++channel)
        meters.append(QJsonObject{{QStringLiteral("peak"), m_engine->peak(channel)},
                                  {QStringLiteral("clipped"), m_engine->clipped(channel)}});
    return meters;
}

QJsonArray ControlServer::spectrumData() const {
    QJsonArray spectrum;
    if (!m_engine)
        return spectrum;
    for (int band = 0; band < m_engine->spectrumBands(); ++band)
        spectrum.append(m_engine->spectrum(band));
    return spectrum;
}

void ControlServer::commit(bool persist) {
    ++m_revision;
    m_state.ensureEqEffect();
    updateResponse();
    if (m_engine)
        m_engine->setEqState(m_state);
    else if (m_controlEq)
        applyEqToGraph();
    if (m_captureEngine)
        m_captureEngine->setEqState(m_state);
    broadcastState();
    emit stateChanged();
    if (persist)
        m_saveTimer.start();
}

void ControlServer::broadcastState() {
    if (m_clients.isEmpty())
        return;
    QJsonObject event{{QStringLiteral("event"), QStringLiteral("state.changed")},
                      {QStringLiteral("revision"), m_revision},
                      {QStringLiteral("state"), legacyResponse()}};
    const QByteArray payload = QJsonDocument(event).toJson(QJsonDocument::Compact) + '\n';
    for (auto it = m_clients.begin(); it != m_clients.end(); ++it) {
        it->socket->write(payload);
        it->socket->flush();
    }
}

void ControlServer::broadcastGraph() {
    if (m_clients.isEmpty())
        return;
    QJsonObject event{{QStringLiteral("event"), QStringLiteral("graph.changed")},
                      {QStringLiteral("graph"), m_graph->snapshotJson()}};
    const QByteArray payload = QJsonDocument(event).toJson(QJsonDocument::Compact) + '\n';
    for (auto it = m_clients.begin(); it != m_clients.end(); ++it) {
        it->socket->write(payload);
        it->socket->flush();
    }
}

void ControlServer::broadcastGraphParameters() {
    const QSet<uint32_t> pending = m_pendingParameterNodes;
    m_pendingParameterNodes.clear();
    if (m_clients.isEmpty() || pending.isEmpty())
        return;
    QJsonArray nodes;
    const QHash<uint32_t, GraphNode> graphNodes = m_graph->nodes();
    for (uint32_t id : pending) {
        const auto it = graphNodes.constFind(id);
        if (it != graphNodes.constEnd())
            nodes.append(m_graph->mixerNode(id).toJson());
    }
    if (nodes.isEmpty())
        return;
    QJsonObject event{{QStringLiteral("event"), QStringLiteral("graph.parameters")},
                      {QStringLiteral("nodes"), nodes}};
    const QByteArray payload = QJsonDocument(event).toJson(QJsonDocument::Compact) + '\n';
    for (auto it = m_clients.begin(); it != m_clients.end(); ++it) {
        it->socket->write(payload);
        it->socket->flush();
    }
}

void ControlServer::processGraphStructure() {
    applyAutoProfiles();
    reconcileRoutingIntent();
    broadcastGraph();
    // A route can become usable without an EQ edit or revision change.
    if (m_recorder.active())
        m_recorder.checkOutput(playbackMonitor());
    const auto status = routingStatus();
    const bool ready = status.value(QStringLiteral("playbackReady")).toBool();
    const auto sink = status.value(QStringLiteral("targetSink")).toInt();
    const auto source = status.value(QStringLiteral("targetSource")).toInt();
    if (ready != m_lastPlaybackReady || uint32_t(sink) != m_lastTargetSink
        || uint32_t(source) != m_lastTargetSource) {
        m_lastPlaybackReady = ready;
        m_lastTargetSink = sink;
        m_lastTargetSource = source;
        broadcastState();
    }
}

void ControlServer::broadcastMeters() {
    if (m_clients.isEmpty() || !m_engine)
        return;
    QJsonObject event{{QStringLiteral("event"), QStringLiteral("meters")},
                      {QStringLiteral("meters"), meterData()},
                      {QStringLiteral("spectrum"), spectrumData()}};
    const QByteArray payload = QJsonDocument(event).toJson(QJsonDocument::Compact) + '\n';
    for (auto it = m_clients.begin(); it != m_clients.end(); ++it) {
        it->socket->write(payload);
        it->socket->flush();
    }
}

void ControlServer::applyCurrentState(bool persist) {
    commit(persist);
}

void ControlServer::flush() {
    m_saveTimer.stop();
    m_store->setState(m_state);
    QString error;
    if (!m_store->save(&error))
        emit errorOccurred(QStringLiteral("could not save Peacepipe state: %1").arg(error));
    if (m_saveError != error) {
        m_saveError = error;
        broadcastState();
    }
}

void ControlServer::applyEqToGraph() {
    const uint32_t id = m_graph->findNodeByName(QStringLiteral("equalizer_apo"));
    if (id == 0)
        return;
    QVector<QPair<QString, double>> values;
    const double preamp = m_state.enabled ? m_state.effectivePreampDb() : 0.0;
    values.append({QStringLiteral("eq_preamp:Gain 1"), m_state.enabled ? std::pow(10.0, preamp / 20.0) : 1.0});
    for (int i = 0; i < 10; ++i) {
        const double gain = m_state.enabled && i < m_state.bands.size()
                                ? std::clamp(m_state.bands[i].gainDb, -60.0, 60.0)
                                : 0.0;
        values.append({QStringLiteral("eq_band_%1:Gain").arg(i), gain});
        if (m_state.enabled && i < m_state.bands.size()) {
            values.append({QStringLiteral("eq_band_%1:Freq").arg(i), m_state.bands[i].frequencyHz});
            values.append({QStringLiteral("eq_band_%1:Q").arg(i), m_state.bands[i].q});
        }
    }
    m_graph->setNodeParamValues(id, values);
}

// The app and widget plot the same logarithmic samples. For split-channel
// EQ, display the loudest channel at each frequency and reserve headroom
// for that channel. Left and right filters never cascade into one another.
void ControlServer::updateResponse() {
    const int rate = m_engine ? m_engine->sampleRate() : m_graph->activeSampleRate();
    const int channels = m_engine ? m_engine->channels() : 2;
    m_state.activeChannelMask = 0;
    for (int ch = 0; ch < channels; ++ch)
        m_state.activeChannelMask |= 1u << speakerIndex(channels, ch);
    const bool split = std::any_of(m_state.bands.cbegin(), m_state.bands.cend(),
                                   [](const EqBand &band) { return band.channel >= 0; });
    std::vector<std::vector<dsp::Coefficients>> chains(split ? channels : 1);
    if (m_state.eqStageEnabled()) {
        for (const EqBand &band : std::as_const(m_state.bands)) {
            if (!band.enabled)
                continue;
            const auto coefficients = DspEngine::coefficientsForBand(band, rate);
            for (int ch = 0; ch < static_cast<int>(chains.size()); ++ch)
                if (band.channel < 0 || band.channel == speakerIndex(channels, ch))
                    chains[ch].push_back(coefficients);
        }
    }

    constexpr int steps = 96;
    constexpr int stride = 4;
    const double high = std::min(20000.0, rate * 0.5 - 1.0);
    const auto responseAt = [&chains, rate](double hz) {
        double db = -120.0;
        for (const auto &chain : chains)
            db = std::max(db, dsp::responseDb(chain, hz, rate));
        return db;
    };
    std::array<double, steps + 1> curve{};
    double peak = std::max({0.0, responseAt(0.0), responseAt(rate * 0.5)});
    for (int i = 0; i <= steps * stride; ++i) {
        const double t = static_cast<double>(i) / (steps * stride);
        const double db = responseAt(20.0 * std::pow(high / 20.0, t));
        peak = std::max(peak, db);
        if (i % stride == 0)
            curve[i / stride] = db;
    }
    // A narrow boost can fall between plotted points, especially at high Q.
    for (const auto &band : std::as_const(m_state.bands))
        if (band.enabled && band.frequencyHz < rate * 0.5)
            peak = std::max(peak, responseAt(band.frequencyHz));
    m_state.combinedHeadroomDb = std::min(60.0, peak);

    const double preamp = m_state.effectivePreampDb();
    m_response = QJsonArray{};
    for (double db : curve)
        m_response.append(m_state.enabled ? std::round((db + preamp) * 100.0) / 100.0 : 0.0);
}

void ControlServer::applyAutoProfiles() {
    const QJsonArray rules = m_state.routing.value(QStringLiteral("autoProfiles")).toArray();
    if (rules.isEmpty())
        return;
    const auto nodes = m_graph->nodes();
    for (const GraphNode &node : nodes) {
        if (!node.isStream || !node.isSink || node.isSource)
            continue;
        const QString key = node.name + QStringLiteral(":") + node.applicationName;
        for (const QJsonValue &value : rules) {
            const QJsonObject rule = value.toObject();
            if (!rule.value(QStringLiteral("enabled")).toBool(true))
                continue;
            const QString contains = rule.value(QStringLiteral("contains")).toString();
            const QString preset = rule.value(QStringLiteral("preset")).toString();
            const QString haystack = (node.applicationName + QStringLiteral(" ")
                                      + node.name + QStringLiteral(" ") + node.mediaClass)
                                         .toLower();
            if (contains.isEmpty() || preset.isEmpty()
                || !haystack.contains(contains.toLower()))
                continue;
            if (m_autoProfileApplied.value(key) == preset)
                break;
            m_autoProfileApplied.insert(key, preset);
            QString error;
            if (setPreset({{QStringLiteral("name"), preset}}, &error))
                commit();
            else
                emit errorOccurred(QStringLiteral("Automatic profile: %1").arg(error));
            break;
        }
    }
}

void ControlServer::reconcileRoutingIntent() {
    if (!m_graph->connected())
        return;
    const QJsonArray virtualNodes = m_state.routing.value(QStringLiteral("virtualNodes")).toArray();
    for (const QJsonValue &value : virtualNodes) {
        const QJsonObject object = value.toObject();
        const QString name = object.value(QStringLiteral("name")).toString();
        if (name.isEmpty() || m_graph->findNodeByName(name) != 0)
            continue;
        const QString description = object.value(QStringLiteral("description")).toString(name);
        const int channels = object.value(QStringLiteral("channels")).toInt(2);
        if (object.value(QStringLiteral("source")).toBool())
            m_graph->createVirtualSource(name, description, channels);
        else
            m_graph->createVirtualSink(name, description, channels);
    }
    const QJsonArray links = m_state.routing.value(QStringLiteral("links")).toArray();
    for (const QJsonValue &value : links) {
        const QJsonObject intent = value.toObject();
        if (!intent.value(QStringLiteral("pin")).toBool(true))
            continue;
        const uint32_t outputNode = m_graph->findNodeByName(
            intent.value(QStringLiteral("outputName")).toString());
        const uint32_t inputNode = m_graph->findNodeByName(
            intent.value(QStringLiteral("inputName")).toString());
        if (outputNode == 0 || inputNode == 0)
            continue;
        const QString outputPort = intent.value(QStringLiteral("outputPort")).toString();
        const QString inputPort = intent.value(QStringLiteral("inputPort")).toString();
        const uint32_t outputPortId = outputPort.isEmpty()
                                          ? m_graph->nodePorts(outputNode, QStringLiteral("out")).value(0)
                                          : m_graph->findPort(outputNode, outputPort);
        const uint32_t inputPortId = inputPort.isEmpty()
                                         ? m_graph->nodePorts(inputNode, QStringLiteral("in")).value(0)
                                         : m_graph->findPort(inputNode, inputPort);
        if (outputPortId == 0 || inputPortId == 0)
            continue;
        bool exists = false;
        const auto graphLinks = m_graph->links();
        for (const GraphLink &link : graphLinks)
            if (link.outputPort == outputPortId && link.inputPort == inputPortId)
                exists = true;
        if (!exists) {
            QString error;
            const bool active = intent.value(QStringLiteral("active")).toBool(true);
            m_graph->createLink(outputNode, inputNode, outputPort, inputPort, true, &error,
                                !active);
        }
    }
}

void ControlServer::restoreConvolutionIrs() {
    if (!m_engine)
        return;
    // The engine's IR slots are positional. Reconcile them from the current
    // ordered effect list after any topology change, and clear stale slots
    // before loading the current mapping.
    m_engine->clearConvolutionImpulses();
    if (m_captureEngine)
        m_captureEngine->clearConvolutionImpulses();
    const QVector<Effect> effects = m_state.effectiveEffects();
    for (const Effect &effect : effects) {
        if (effect.type != QStringLiteral("convolution") || !effect.enabled)
            continue;
        const QString path = effect.params.value(QStringLiteral("irPath")).toString();
        if (path.isEmpty())
            continue;
        QString error;
        QJsonObject request{{QStringLiteral("id"), effect.id},
                            {QStringLiteral("path"), path},
                            {QStringLiteral("enable"), false}};
        if (!setConvolutionIr(request, &error)) {
            for (Effect &stored : m_state.effects) {
                if (stored.id == effect.id) {
                    stored.enabled = false;
                    break;
                }
            }
            m_saveTimer.start();
            emit errorOccurred(QStringLiteral("Could not restore impulse response for %1: %2")
                                   .arg(effect.id, error));
        }
    }
}

void ControlServer::rememberForUndo(const QJsonObject &before) {
    if (before.isEmpty())
        return;
    m_undo.append(before);
    while (m_undo.size() > 100)
        m_undo.removeFirst();
    m_redo.clear();
}

void ControlServer::restoreStateObject(const QJsonObject &object, bool preserveCollections) {
    ValidationResult validation;
    EqState restored = EqState::fromJson(object, &validation);
    if (!validation.ok) {
        emit errorOccurred(QStringLiteral("cannot restore invalid state: %1")
                               .arg(validation.errors.join(QStringLiteral("; "))));
        return;
    }
    if (preserveCollections) {
        restored.customPresets = m_state.customPresets;
        restored.comparisonSlots = m_state.comparisonSlots;
        restored.snapshots = m_state.snapshots;
        restored.presetMetadata = m_state.presetMetadata;
        restored.routing = m_state.routing;
        restored.settings = m_state.settings;
    }
    // Local view and recording preferences are independent of audio history.
    for (const auto &key : {QStringLiteral("mode"), QStringLiteral("recordingFolder")})
        restored.settings.insert(key, m_state.settings.value(key));
    m_state = restored;
}

bool ControlServer::undo(QString *error) {
    if (m_undo.isEmpty()) {
        *error = QStringLiteral("nothing to undo");
        return false;
    }
    m_redo.append(m_state.toJson());
    const QJsonObject previous = m_undo.takeLast();
    restoreStateObject(previous, false);
    return true;
}

bool ControlServer::redo(QString *error) {
    if (m_redo.isEmpty()) {
        *error = QStringLiteral("nothing to redo");
        return false;
    }
    m_undo.append(m_state.toJson());
    const QJsonObject next = m_redo.takeLast();
    restoreStateObject(next, false);
    return true;
}

bool ControlServer::setBands(const QJsonObject &request, QString *error) {
    const QJsonArray array = request.value(QStringLiteral("bands")).toArray();
    if (array.isEmpty() || array.size() > kMaximumBands) {
        *error = QStringLiteral("bands must contain 1..%1 entries").arg(kMaximumBands);
        return false;
    }
    QVector<EqBand> bands;
    for (const QJsonValue &value : array) {
        bool ok = false;
        QString bandError;
        const EqBand band = EqBand::fromJson(value.toObject(), &ok, &bandError);
        if (!ok) {
            *error = bandError;
            return false;
        }
        bands.append(band);
    }
    m_state.bands = bands;
    m_state.preset = QStringLiteral("Custom");
    return true;
}

bool ControlServer::addBand(const QJsonObject &request, QString *error) {
    if (m_state.bands.size() >= kMaximumBands) {
        *error = QStringLiteral("maximum band count reached");
        return false;
    }
    EqBand band;
    band.frequencyHz = std::clamp(request.value(QStringLiteral("freq")).toDouble(1000.0),
                                  1.0, 384000.0);
    band.gainDb = std::clamp(request.value(QStringLiteral("gain")).toDouble(0.0), -60.0, 60.0);
    band.q = std::clamp(request.value(QStringLiteral("q")).toDouble(1.41), 0.01, 100.0);
    band.type = request.value(QStringLiteral("type")).toString(QStringLiteral("peak"));
    band.channel = request.value(QStringLiteral("channel")).toInt(-1);
    band.enabled = request.value(QStringLiteral("enabled")).toBool(true);
    int index = m_state.bands.size();
    if (request.contains(QStringLiteral("index"))
        && !intNumber(request, QStringLiteral("index"), &index)) {
        *error = QStringLiteral("invalid band index");
        return false;
    }
    index = std::clamp(index, 0, static_cast<int>(m_state.bands.size()));
    m_state.bands.insert(index, band);
    m_state.preset = QStringLiteral("Custom");
    return true;
}

bool ControlServer::removeBand(const QJsonObject &request, QString *error) {
    if (m_state.bands.size() <= 1) {
        *error = QStringLiteral("the EQ must keep at least one band");
        return false;
    }
    int index = 0;
    const bool ok = intNumber(request, QStringLiteral("index"), &index);
    if (!ok || index < 0 || index >= m_state.bands.size()) {
        *error = QStringLiteral("invalid band index");
        return false;
    }
    m_state.bands.removeAt(index);
    m_state.preset = QStringLiteral("Custom");
    return true;
}

bool ControlServer::setBandLayout(const QJsonObject &request, QString *error) {
    int count = 0;
    if (request.contains(QStringLiteral("count")))
        intNumber(request, QStringLiteral("count"), &count);
    else if (request.contains(QStringLiteral("bands")))
        intNumber(request, QStringLiteral("bands"), &count);
    if (count != 10 && count != 15 && count != 31) {
        *error = QStringLiteral("layout must be 10, 15 or 31 bands");
        return false;
    }
    const QVector<double> frequencies = EqState::standardFrequencies(count);
    QVector<EqBand> bands;
    for (double frequency : frequencies) {
        EqBand band;
        band.frequencyHz = frequency;
        band.q = count == 31 ? 4.3 : count == 15 ? 2.0 : 1.41;
        bands.append(band);
    }
    m_state.bands = bands;
    m_state.preset = QStringLiteral("Custom");
    return true;
}

bool ControlServer::setHeadroomMode(const QJsonObject &request, QString *error) {
    const QString mode = request.value(QStringLiteral("mode")).toString(
        request.value(QStringLiteral("value")).toString());
    if (mode != QStringLiteral("legacy") && mode != QStringLiteral("combined")) {
        *error = QStringLiteral("headroom mode must be legacy or combined");
        return false;
    }
    m_state.headroomMode = mode;
    return true;
}

bool ControlServer::addEffect(const QJsonObject &request, QString *error) {
    static const QStringList allowed{QStringLiteral("limiter"), QStringLiteral("compressor"),
        QStringLiteral("expander"), QStringLiteral("gate"), QStringLiteral("deesser"),
        QStringLiteral("channel"), QStringLiteral("stereo"), QStringLiteral("convolution"),
        QStringLiteral("noiseSuppression")};
    const QString type = request.value(QStringLiteral("type")).toString();
    if (!allowed.contains(type)) {
        *error = QStringLiteral("unknown effect type: %1").arg(type);
        return false;
    }
    int effectSlots = 0;
    for (const Effect &existing : m_state.effects)
        if (existing.type != QStringLiteral("eq"))
            ++effectSlots;
    if (effectSlots >= kMaxEffectSlots) {
        *error = QStringLiteral("maximum of %1 effect slots reached").arg(kMaxEffectSlots);
        return false;
    }
    m_state.ensureEqEffect();
    Effect effect = Effect::create(type);
    QString base = type;
    QString id = base;
    int suffix = 2;
    QSet<QString> ids;
    for (const Effect &existing : m_state.effects)
        ids.insert(existing.id);
    while (ids.contains(id))
        id = QStringLiteral("%1-%2").arg(base).arg(suffix++);
    effect.id = id;
    m_state.effects.append(effect);
    return true;
}

bool ControlServer::removeEffect(const QJsonObject &request, QString *error) {
    const QString id = request.value(QStringLiteral("id")).toString();
    for (int i = 0; i < m_state.effects.size(); ++i) {
        if (m_state.effects[i].id != id)
            continue;
        if (m_state.effects[i].type == QStringLiteral("eq")) {
            *error = QStringLiteral("the EQ stage cannot be removed; disable it instead");
            return false;
        }
        m_state.effects.removeAt(i);
        return true;
    }
    *error = QStringLiteral("unknown effect");
    return false;
}

bool ControlServer::moveEffect(const QJsonObject &request, QString *error) {
    const QString id = request.value(QStringLiteral("id")).toString();
    int index = 0;
    const bool indexOk = intNumber(request, QStringLiteral("index"), &index);
    if (!indexOk || index < 0 || index >= m_state.effects.size()) {
        *error = QStringLiteral("invalid effect index");
        return false;
    }
    int from = -1;
    for (int i = 0; i < m_state.effects.size(); ++i)
        if (m_state.effects[i].id == id)
            from = i;
    if (from < 0) {
        *error = QStringLiteral("unknown effect");
        return false;
    }
    const Effect effect = m_state.effects.takeAt(from);
    m_state.effects.insert(index, effect);
    return true;
}

bool ControlServer::setEffectEnabled(const QJsonObject &request, QString *error) {
    const QString id = request.value(QStringLiteral("id")).toString();
    bool ok = false;
    const bool enabled = parseBool(request.value(QStringLiteral("enabled")), &ok);
    if (!ok) {
        *error = QStringLiteral("invalid effect enabled value");
        return false;
    }
    for (Effect &effect : m_state.effects) {
        if (effect.id == id) {
            effect.enabled = enabled;
            return true;
        }
    }
    *error = QStringLiteral("unknown effect");
    return false;
}

bool ControlServer::setEffectParam(const QJsonObject &request, QString *error) {
    const QString id = request.value(QStringLiteral("id")).toString();
    const QString key = request.value(QStringLiteral("key")).toString();
    if (key.isEmpty() || key == QStringLiteral("irPath")) {
        *error = QStringLiteral("invalid effect parameter");
        return false;
    }
    const QJsonValue value = request.value(QStringLiteral("value"));
    QString validationError;
    if (!validEffectParameter(key, value, &validationError)) {
        *error = validationError;
        return false;
    }
    for (Effect &effect : m_state.effects) {
        if (effect.id == id) {
            effect.params.insert(key, value);
            return true;
        }
    }
    *error = QStringLiteral("unknown effect");
    return false;
}

bool ControlServer::setEffectParams(const QJsonObject &request, QString *error) {
    const QString id = request.value(QStringLiteral("id")).toString();
    const QJsonObject params = request.value(QStringLiteral("params")).toObject();
    if (params.isEmpty()) {
        *error = QStringLiteral("no effect parameters supplied");
        return false;
    }
    for (auto it = params.constBegin(); it != params.constEnd(); ++it) {
        if (it.key() == QStringLiteral("irPath"))
            continue;
        QString validationError;
        if (!validEffectParameter(it.key(), it.value(), &validationError)) {
            *error = validationError;
            return false;
        }
    }
    for (Effect &effect : m_state.effects) {
        if (effect.id == id) {
            for (auto it = params.constBegin(); it != params.constEnd(); ++it) {
                if (it.key() != QStringLiteral("irPath"))
                    effect.params.insert(it.key(), it.value());
            }
            return true;
        }
    }
    *error = QStringLiteral("unknown effect");
    return false;
}

int ControlServer::effectSlotForId(const QString &id) const {
    const QVector<Effect> effects = m_state.effectiveEffects();
    int slot = 0;
    for (const Effect &effect : effects) {
        if (effect.type == QStringLiteral("eq"))
            continue;
        if (effect.id == id)
            return slot;
        ++slot;
    }
    return -1;
}

bool ControlServer::setConvolutionIr(const QJsonObject &request, QString *error) {
    const QString id = request.value(QStringLiteral("id")).toString();
    const QString path = request.value(QStringLiteral("path")).toString();
    const bool enable = request.value(QStringLiteral("enable")).toBool(true);
    if (id.isEmpty() || path.isEmpty()) {
        *error = QStringLiteral("convolution requires effect id and IR path");
        return false;
    }
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        *error = QStringLiteral("cannot open impulse response: %1").arg(path);
        return false;
    }
    const QByteArray data = file.readAll();
    if (data.size() < 44 || data.left(4) != "RIFF" || data.mid(8, 4) != "WAVE") {
        *error = QStringLiteral("impulse response is not a RIFF/WAVE file");
        return false;
    }
    int offset = 12;
    QByteArray format;
    QByteArray samples;
    while (offset + 8 <= data.size()) {
        const QByteArray id = data.mid(offset, 4);
        const quint32 size = static_cast<quint32>(static_cast<quint8>(data[offset + 4]))
                             | (static_cast<quint32>(static_cast<quint8>(data[offset + 5])) << 8)
                             | (static_cast<quint32>(static_cast<quint8>(data[offset + 6])) << 16)
                             | (static_cast<quint32>(static_cast<quint8>(data[offset + 7])) << 24);
        const QByteArray payload = data.mid(offset + 8, size);
        if (id == "fmt ")
            format = payload;
        else if (id == "data")
            samples = payload;
        offset += 8 + static_cast<int>(size) + (size & 1);
    }
    if (format.size() < 16 || samples.isEmpty()) {
        *error = QStringLiteral("impulse response has no audio data");
        return false;
    }
    auto read16 = [](const QByteArray &bytes, int at) {
        return static_cast<quint16>(static_cast<quint8>(bytes[at]))
               | (static_cast<quint16>(static_cast<quint8>(bytes[at + 1])) << 8);
    };
    auto read32 = [](const QByteArray &bytes, int at) {
        return static_cast<quint32>(static_cast<quint8>(bytes[at]))
               | (static_cast<quint32>(static_cast<quint8>(bytes[at + 1])) << 8)
               | (static_cast<quint32>(static_cast<quint8>(bytes[at + 2])) << 16)
               | (static_cast<quint32>(static_cast<quint8>(bytes[at + 3])) << 24);
    };
    const quint16 encoding = read16(format, 0);
    const int channels = read16(format, 2);
    const int sampleRate = static_cast<int>(read32(format, 4));
    const int bits = read16(format, 14);
    if ((encoding != 1 && encoding != 3) || channels < 1 || channels > 8
        || sampleRate < 8000 || sampleRate > 384000
        || !((encoding == 1 && (bits == 16 || bits == 24 || bits == 32))
             || (encoding == 3 && (bits == 32 || bits == 64)))) {
        *error = QStringLiteral("unsupported impulse response format (need PCM16/24/32 or float32/64)");
        return false;
    }
    const int bytesPerSample = bits / 8;
    const int frames = samples.size() / (channels * bytesPerSample);
    if (frames <= 0 || frames > 5 * sampleRate) {
        *error = QStringLiteral("impulse response length must be between one sample and five seconds");
        return false;
    }
    QVector<float> channelData(channels * frames, 0.0F);
    for (int frame = 0; frame < frames; ++frame) {
        for (int channel = 0; channel < channels; ++channel) {
            const int at = (frame * channels + channel) * bytesPerSample;
            float value = 0.0F;
            if (encoding == 1 && bits == 16) {
                const qint16 sample = static_cast<qint16>(read16(samples, at));
                value = sample / 32768.0F;
            } else if (encoding == 1 && bits == 24) {
                qint32 sample = static_cast<quint8>(samples[at])
                                | (static_cast<quint8>(samples[at + 1]) << 8)
                                | (static_cast<quint8>(samples[at + 2]) << 16);
                if (sample & 0x800000)
                    sample |= ~0xFFFFFF;
                value = sample / 8388608.0F;
            } else if (encoding == 1 && bits == 32) {
                const qint32 sample = static_cast<qint32>(read32(samples, at));
                value = static_cast<float>(sample / 2147483648.0);
            } else if (encoding == 3 && bits == 32) {
                float sample = 0.0F;
                const quint32 raw = read32(samples, at);
                std::memcpy(&sample, &raw, sizeof(sample));
                value = sample;
            } else if (encoding == 3 && bits == 64) {
                const quint64 low = read32(samples, at);
                const quint64 high = read32(samples, at + 4);
                const quint64 raw = low | (high << 32);
                double sample = 0.0;
                std::memcpy(&sample, &raw, sizeof(sample));
                value = static_cast<float>(sample);
            }
            if (!std::isfinite(value)) {
                *error = QStringLiteral("impulse response contains non-finite samples");
                return false;
            }
            channelData[frame * channels + channel] = value;
        }
    }
    const QString directory = QDir(m_store->configDirectory()).filePath(QStringLiteral("impulses"));
    if (!QDir().mkpath(directory)) {
        *error = QStringLiteral("cannot create impulse response directory");
        return false;
    }
    const QByteArray hash = QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex().left(16);
    const QString storedName = QStringLiteral("%1-%2").arg(QString::fromLatin1(hash),
                                                           QFileInfo(path).fileName());
    const QString storedPath = QDir(directory).filePath(storedName);
    if (!QFileInfo::exists(storedPath)) {
        QSaveFile copy(storedPath);
        if (!copy.open(QIODevice::WriteOnly) || copy.write(data) != data.size()
            || !copy.commit()) {
            *error = QStringLiteral("cannot store impulse response");
            return false;
        }
    }
    // Deinterleave into contiguous per-channel buffers before handing to the
    // DSP engine; the interleaved source is no longer needed afterward.
    QVector<float> planar(channels * frames, 0.0F);
    for (int frame = 0; frame < frames; ++frame)
        for (int channel = 0; channel < channels; ++channel)
            planar[channel * frames + frame] = channelData[frame * channels + channel];
    QVector<const float *> planarPointers;
    for (int channel = 0; channel < channels; ++channel)
        planarPointers.append(planar.constData() + channel * frames);
    const int slot = effectSlotForId(id);
    if (slot >= 0 && m_engine) {
        QString engineError;
        if (!m_engine->setConvolutionImpulse(slot, planarPointers.constData(), channels,
                                             frames, sampleRate, &engineError)) {
            *error = engineError;
            return false;
        }
    }
    if (slot >= 0 && m_captureEngine) {
        QString engineError;
        if (!m_captureEngine->setConvolutionImpulse(slot, planarPointers.constData(),
                                                    channels, frames, sampleRate,
                                                    &engineError)) {
            *error = QStringLiteral("capture DSP: %1").arg(engineError);
            return false;
        }
    }
    for (Effect &effect : m_state.effects) {
        if (effect.id == id) {
            if (enable)
                effect.enabled = true;
            effect.params.insert(QStringLiteral("irPath"), storedPath);
            effect.params.insert(QStringLiteral("irRate"), sampleRate);
            effect.params.insert(QStringLiteral("irChannels"), channels);
            effect.params.insert(QStringLiteral("irFrames"), frames);
            effect.params.insert(QStringLiteral("latencyFrames"), m_engine ? 256 : 0);
            return true;
        }
    }
    *error = QStringLiteral("unknown effect");
    return false;
}

bool ControlServer::saveSnapshot(const QJsonObject &request, QString *error) {
    const QString name = request.value(QStringLiteral("name")).toString().trimmed();
    if (name.isEmpty() || name.size() > 64) {
        *error = QStringLiteral("invalid snapshot name");
        return false;
    }
    if (m_state.snapshots.size() >= 64 && !m_state.snapshots.contains(name)) {
        *error = QStringLiteral("snapshot limit reached");
        return false;
    }
    m_state.snapshots.insert(name, QJsonObject{
        {QStringLiteral("created"), QDateTime::currentDateTimeUtc().toString(Qt::ISODate)},
        {QStringLiteral("state"), m_state.snapshotState()}});
    return true;
}

bool ControlServer::recallSnapshot(const QJsonObject &request, QString *error) {
    const QString name = request.value(QStringLiteral("name")).toString();
    const QJsonObject snapshot = m_state.snapshots.value(name).toObject();
    if (snapshot.isEmpty()) {
        *error = QStringLiteral("unknown snapshot");
        return false;
    }
    const QJsonObject state = snapshot.value(QStringLiteral("state")).toObject();
    ValidationResult validation;
    const EqState restored = EqState::fromJson(state, &validation);
    if (!validation.ok) {
        *error = validation.errors.join(QStringLiteral("; "));
        return false;
    }
    restoreStateObject(state, true);
    restoreConvolutionIrs();
    return true;
}

bool ControlServer::deleteSnapshot(const QJsonObject &request, QString *error) {
    const QString name = request.value(QStringLiteral("name")).toString();
    if (!m_state.snapshots.contains(name)) {
        *error = QStringLiteral("unknown snapshot");
        return false;
    }
    m_state.snapshots.remove(name);
    return true;
}

bool ControlServer::setPresetFavorite(const QJsonObject &request, QString *error) {
    const QString name = request.value(QStringLiteral("name")).toString();
    if (name.isEmpty()) {
        *error = QStringLiteral("preset name is required");
        return false;
    }
    if (m_state.presetMetadata.size() >= 512 && !m_state.presetMetadata.contains(name)) {
        *error = QStringLiteral("preset metadata limit reached");
        return false;
    }
    QJsonObject metadata = m_state.presetMetadata.value(name).toObject();
    metadata.insert(QStringLiteral("favorite"), request.value(QStringLiteral("favorite")).toBool());
    m_state.presetMetadata.insert(name, metadata);
    return true;
}

bool ControlServer::setPresetTags(const QJsonObject &request, QString *error) {
    const QString name = request.value(QStringLiteral("name")).toString();
    if (name.isEmpty()) {
        *error = QStringLiteral("preset name is required");
        return false;
    }
    const QJsonArray tags = request.value(QStringLiteral("tags")).toArray();
    if (tags.size() > 32) {
        *error = QStringLiteral("too many tags");
        return false;
    }
    for (const QJsonValue &tag : tags)
        if (!tag.isString() || tag.toString().size() > 64) {
            *error = QStringLiteral("invalid tag");
            return false;
        }
    if (m_state.presetMetadata.size() >= 512 && !m_state.presetMetadata.contains(name)) {
        *error = QStringLiteral("preset metadata limit reached");
        return false;
    }
    QJsonObject metadata = m_state.presetMetadata.value(name).toObject();
    metadata.insert(QStringLiteral("tags"), tags);
    m_state.presetMetadata.insert(name, metadata);
    return true;
}

bool ControlServer::importEasyEffects(const QJsonObject &request, QString *error) {
    const QString path = request.value(QStringLiteral("path")).toString();
    QByteArray data = request.value(QStringLiteral("text")).toString().toUtf8();
    if (data.isEmpty() && !path.isEmpty()) {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly)) {
            *error = QStringLiteral("cannot open EasyEffects preset");
            return false;
        }
        data = file.readAll();
    }
    QJsonParseError parseError{};
    const QJsonDocument document = QJsonDocument::fromJson(data, &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
        *error = QStringLiteral("invalid EasyEffects JSON: %1").arg(parseError.errorString());
        return false;
    }
    const QJsonObject root = document.object();
    const bool apply = request.value(QStringLiteral("apply")).toBool(true);
    QJsonArray unsupported;
    QJsonArray importedEffects;
    QVector<EqBand> importedBands;
    double preamp = 0.0;
    const QStringList sections{QStringLiteral("output"), QStringLiteral("input")};
    for (const QString &sectionName : sections) {
        const QJsonObject section = root.value(sectionName).toObject();
        if (section.isEmpty())
            continue;
        QStringList pluginOrder;
        const QJsonArray order = section.value(QStringLiteral("plugins_order")).toArray();
        for (const QJsonValue &value : order)
            pluginOrder.append(value.toString());
        for (auto it = section.constBegin(); it != section.constEnd(); ++it) {
            if (it.key() != QStringLiteral("plugins_order") && it.value().isObject()
                && !pluginOrder.contains(it.key()))
                pluginOrder.append(it.key());
        }
        for (const QString &plugin : pluginOrder) {
            const QJsonObject object = section.value(plugin).toObject();
            if (object.isEmpty())
                continue;
            const QString kind = plugin.section('#', 0, 0).toLower();
            const bool isEq = kind.contains(QStringLiteral("equalizer"));
            if (isEq) {
                if (sectionName == QStringLiteral("input"))
                    continue;
                const auto parseBandObject = [&](const QJsonObject &bandObject, int channel) {
                    for (auto it = bandObject.constBegin(); it != bandObject.constEnd(); ++it) {
                        if (!it.key().startsWith(QStringLiteral("band")) || !it.value().isObject())
                            continue;
                        const QJsonObject band = it.value().toObject();
                        EqBand eq;
                        eq.frequencyHz = band.value(QStringLiteral("frequency")).toDouble(1000.0);
                        eq.gainDb = band.value(QStringLiteral("gain")).toDouble(0.0);
                        eq.q = band.value(QStringLiteral("q")).toDouble(
                            band.value(QStringLiteral("quality")).toDouble(1.41));
                        eq.channel = channel;
                        eq.enabled = !band.value(QStringLiteral("mute")).toBool(false);
                        const QString type = band.value(QStringLiteral("type")).toString().toLower();
                        if (type.contains(QStringLiteral("lo-shelf")) || type.contains(QStringLiteral("lowshelf")))
                            eq.type = QStringLiteral("lowShelf");
                        else if (type.contains(QStringLiteral("hi-shelf")) || type.contains(QStringLiteral("highshelf")))
                            eq.type = QStringLiteral("highShelf");
                        else if (type.contains(QStringLiteral("lo-pass")) || type.contains(QStringLiteral("lowpass")))
                            eq.type = QStringLiteral("lowPass");
                        else if (type.contains(QStringLiteral("hi-pass")) || type.contains(QStringLiteral("highpass")))
                            eq.type = QStringLiteral("highPass");
                        else if (type.contains(QStringLiteral("notch")))
                            eq.type = QStringLiteral("notch");
                        else if (type.contains(QStringLiteral("bandpass")))
                            eq.type = QStringLiteral("bandPass");
                        else if (type.contains(QStringLiteral("allpass")))
                            eq.type = QStringLiteral("allPass");
                        else
                            eq.type = QStringLiteral("peak");
                        const QString mode = band.value(QStringLiteral("mode")).toString();
                        if (!mode.isEmpty() && mode != QStringLiteral("APO (DR)")) {
                            unsupported.append(QJsonObject{{QStringLiteral("plugin"), plugin},
                                                           {QStringLiteral("band"), it.key()},
                                                           {QStringLiteral("reason"),
                                                            QStringLiteral("RLC/BT band mode is not transparently equivalent")}});
                        }
                        importedBands.append(eq);
                    }
                };
                parseBandObject(object, -1);
                parseBandObject(object.value(QStringLiteral("left")).toObject(), 0);
                parseBandObject(object.value(QStringLiteral("right")).toObject(), 1);
                preamp += object.value(QStringLiteral("input-gain")).toDouble(0.0);
                continue;
            }
            Effect effect;
            if (kind.contains(QStringLiteral("limiter"))) {
                effect = Effect::create(QStringLiteral("limiter"));
                effect.params[QStringLiteral("ceilingDb")] = object.value(QStringLiteral("threshold")).toDouble(-1.0);
                effect.params[QStringLiteral("attackMs")] = object.value(QStringLiteral("attack")).toDouble(1.0);
                effect.params[QStringLiteral("releaseMs")] = object.value(QStringLiteral("release")).toDouble(100.0);
                effect.params[QStringLiteral("lookaheadMs")] = object.value(QStringLiteral("lookahead")).toDouble(5.0);
            } else if (kind.contains(QStringLiteral("compressor"))) {
                effect = Effect::create(QStringLiteral("compressor"));
                effect.params[QStringLiteral("thresholdDb")] = object.value(QStringLiteral("threshold")).toDouble(-18.0);
                effect.params[QStringLiteral("ratio")] = object.value(QStringLiteral("ratio")).toDouble(4.0);
                effect.params[QStringLiteral("attackMs")] = object.value(QStringLiteral("attack")).toDouble(10.0);
                effect.params[QStringLiteral("releaseMs")] = object.value(QStringLiteral("release")).toDouble(120.0);
                effect.params[QStringLiteral("kneeDb")] = object.value(QStringLiteral("knee")).toDouble(6.0);
                effect.params[QStringLiteral("makeupDb")] = object.value(QStringLiteral("makeup")).toDouble(0.0);
                effect.params[QStringLiteral("mix")] = object.value(QStringLiteral("mix")).toDouble(1.0);
            } else if (kind.contains(QStringLiteral("gate"))) {
                effect = Effect::create(QStringLiteral("gate"));
                effect.params[QStringLiteral("thresholdDb")] = object.value(QStringLiteral("threshold")).toDouble(-45.0);
                effect.params[QStringLiteral("attackMs")] = object.value(QStringLiteral("attack")).toDouble(1.0);
                effect.params[QStringLiteral("releaseMs")] = object.value(QStringLiteral("release")).toDouble(120.0);
            } else if (kind.contains(QStringLiteral("deesser"))) {
                effect = Effect::create(QStringLiteral("deesser"));
                effect.params[QStringLiteral("thresholdDb")] = object.value(QStringLiteral("threshold")).toDouble(-18.0);
                effect.params[QStringLiteral("ratio")] = object.value(QStringLiteral("ratio")).toDouble(4.0);
            } else if (kind.contains(QStringLiteral("stereo"))) {
                effect = Effect::create(QStringLiteral("stereo"));
                effect.params[QStringLiteral("balance")] = object.value(QStringLiteral("balance-out")).toDouble(0.0);
                effect.params[QStringLiteral("width")] = object.value(QStringLiteral("stereo-base")).toDouble(1.0);
            } else if (kind.contains(QStringLiteral("bass"))) {
                effect = Effect::create(QStringLiteral("stereo"));
                effect.params[QStringLiteral("bassDb")] = object.value(QStringLiteral("amount")).toDouble(0.0);
            } else if (kind.contains(QStringLiteral("loudness"))) {
                effect = Effect::create(QStringLiteral("stereo"));
                effect.params[QStringLiteral("loudnessDb")] = object.value(QStringLiteral("volume")).toDouble(0.0);
            } else {
                unsupported.append(QJsonObject{{QStringLiteral("plugin"), plugin},
                                               {QStringLiteral("section"), sectionName},
                                               {QStringLiteral("reason"),
                                                QStringLiteral("no equivalent native effect")}});
                continue;
            }
            if (sectionName == QStringLiteral("input") && effect.type != QStringLiteral("convolution")) {
                unsupported.append(QJsonObject{{QStringLiteral("plugin"), plugin},
                                               {QStringLiteral("section"), sectionName},
                                               {QStringLiteral("reason"),
                                                QStringLiteral("input-side effect requires the microphone chain")}});
                continue;
            }
            importedEffects.append(effect.toJson());
        }
    }
    QJsonObject report{{QStringLiteral("version"), QStringLiteral("peacepipe-migration-v1")},
                       {QStringLiteral("source"), path},
                       {QStringLiteral("bands"), importedBands.size()},
                       {QStringLiteral("effects"), importedEffects},
                       {QStringLiteral("unsupported"), unsupported}};
    if (apply) {
        if (!importedBands.isEmpty()) {
            m_state.bands = importedBands;
            m_state.preampDb = preamp;
        }
        m_state.ensureEqEffect();
        QSet<QString> existing;
        for (const Effect &effect : m_state.effects)
            existing.insert(effect.id);
        for (const QJsonValue &value : importedEffects) {
            Effect effect = Effect::fromJson(value.toObject());
            if (effect.type == QStringLiteral("convolution") || effect.type.isEmpty())
                continue;
            QString id = effect.type;
            int suffix = 2;
            while (existing.contains(id))
                id = QStringLiteral("%1-%2").arg(effect.type).arg(suffix++);
            effect.id = id;
            existing.insert(id);
            m_state.effects.append(effect);
        }
        m_state.preset = QStringLiteral("Custom");
        m_state.extra.insert(QStringLiteral("easyEffectsMigration"), report);
    }
    m_auxiliary.insert(QStringLiteral("migration"), report);
    return apply;
}

bool ControlServer::importPeaceAutomation(const QJsonObject &request, QString *error) {
    const QString path = request.value(QStringLiteral("path")).toString();
    QByteArray data = request.value(QStringLiteral("text")).toString().toUtf8();
    if (data.isEmpty() && !path.isEmpty()) {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly)) {
            *error = QStringLiteral("cannot open Peace automation file");
            return false;
        }
        data = file.readAll();
    }
    if (data.contains('\0')) {
        *error = QStringLiteral("binary .peaceset files are not supported; export/inspect the INI representation");
        return false;
    }
    const bool apply = request.value(QStringLiteral("apply")).toBool(true);
    QJsonArray rules;
    QJsonArray unsupported;
    QString section;
    QMap<QString, QString> values;
    auto flush = [&] {
        if (section.isEmpty())
            return;
        QString application;
        QString preset;
        for (auto it = values.constBegin(); it != values.constEnd(); ++it) {
            const QString key = it.key().toLower();
            if (key.contains(QStringLiteral("application")) || key == QStringLiteral("app")
                || key.contains(QStringLiteral("process")) || key.contains(QStringLiteral("window")))
                application = it.value();
            if (key.contains(QStringLiteral("preset")) || key.contains(QStringLiteral("profile")))
                preset = it.value();
        }
        if (!application.isEmpty() && !preset.isEmpty()) {
            rules.append(QJsonObject{{QStringLiteral("enabled"), true},
                                     {QStringLiteral("contains"), application},
                                     {QStringLiteral("preset"), preset},
                                     {QStringLiteral("source"), section}});
        } else {
            QJsonObject entry{{QStringLiteral("section"), section}};
            for (auto it = values.constBegin(); it != values.constEnd(); ++it)
                entry.insert(it.key(), it.value());
            unsupported.append(entry);
        }
    };
    const QString text = QString::fromUtf8(data);
    const QStringList lines = text.split('\n');
    for (QString line : lines) {
        line = line.trimmed();
        if (line.isEmpty() || line.startsWith('#') || line.startsWith(';'))
            continue;
        if (line.startsWith('[') && line.endsWith(']')) {
            flush();
            section = line.mid(1, line.size() - 2);
            values.clear();
            continue;
        }
        const int equals = line.indexOf('=');
        if (equals > 0)
            values.insert(line.left(equals).trimmed(), line.mid(equals + 1).trimmed());
        else
            values.insert(QStringLiteral("entry%1").arg(values.size()), line);
    }
    flush();
    QJsonObject report{{QStringLiteral("version"), QStringLiteral("peacepipe-migration-v1")},
                       {QStringLiteral("source"), path},
                       {QStringLiteral("rules"), rules},
                       {QStringLiteral("unsupported"), unsupported},
                       {QStringLiteral("note"),
                        QStringLiteral("Windows executable/window automation is preserved as metadata; "
                                       "Linux rules use application/PipeWire properties.")}};
    if (apply) {
        QJsonObject routing = m_state.routing;
        QJsonArray existing = routing.value(QStringLiteral("autoProfiles")).toArray();
        for (const QJsonValue &rule : rules)
            existing.append(rule);
        routing.insert(QStringLiteral("autoProfiles"), existing);
        m_state.routing = routing;
        m_state.extra.insert(QStringLiteral("peaceAutomation"), report);
    }
    m_auxiliary.insert(QStringLiteral("migration"), report);
    return apply;
}

bool ControlServer::importFile(const QJsonObject &request, QString *error) {
    const QString path = request.value(QStringLiteral("path")).toString();
    const QString text = request.value(QStringLiteral("text")).toString();
    const bool allowPartial = request.value(QStringLiteral("allowPartial")).toBool(false);
    if (path.isEmpty() && text.isEmpty()) {
        *error = QStringLiteral("import requires a path or text");
        return false;
    }
    const compat::EqDocument document = path.isEmpty()
        ? compat::parseAuto(text.toStdString(), request.value(QStringLiteral("name")).toString().toStdString())
        : compat::parseFile(path.toStdString());
    QJsonArray diagnostics;
    for (const compat::Diagnostic &diagnostic : document.diagnostics) {
        diagnostics.append(QJsonObject{{QStringLiteral("line"), static_cast<qint64>(diagnostic.line)},
                                       {QStringLiteral("severity"), static_cast<int>(diagnostic.severity)},
                                       {QStringLiteral("message"), QString::fromStdString(diagnostic.message)}});
        if (diagnostic.severity == compat::Severity::error && !allowPartial) {
            *error = QString::fromStdString(diagnostic.message);
            return false;
        }
    }
    QJsonArray unsupported;
    for (const compat::UnsupportedEntry &entry : document.unsupported)
        unsupported.append(QJsonObject{{QStringLiteral("line"), static_cast<qint64>(entry.line)},
                                       {QStringLiteral("section"), QString::fromStdString(entry.section)},
                                       {QStringLiteral("text"), QString::fromStdString(entry.text)}});
    QJsonArray includes;
    for (const compat::IncludeDirective &include : document.includes)
        includes.append(QJsonObject{{QStringLiteral("line"), static_cast<qint64>(include.line)},
                                    {QStringLiteral("path"), QString::fromStdString(include.path)}});
    QJsonArray metadata;
    for (const compat::MetadataEntry &entry : document.metadata)
        metadata.append(QJsonObject{{QStringLiteral("line"), static_cast<qint64>(entry.line)},
                                    {QStringLiteral("section"), QString::fromStdString(entry.section)},
                                    {QStringLiteral("key"), QString::fromStdString(entry.key)},
                                    {QStringLiteral("value"), QString::fromStdString(entry.value)}});
    QVector<EqBand> bands;
    // APO puts the selection on each filter. Peace can supply a selection
    // for a whole speaker bank. Never turn a named speaker into a master EQ.
    bool partial = document.hasErrors();
    const auto addSelected = [&](EqBand band, const std::optional<compat::ChannelMask> &mask) {
        if (!mask) {
            bands.append(band);
            return;
        }
        const QString name = QString::fromStdString(mask->text);
        band.extra.insert(QStringLiteral("channelMask"), name);
        if (!mask->bits) {
            partial = true;
            if (!allowPartial)
                *error = QStringLiteral("Unrecognized channel selection: %1").arg(name);
            unsupported.append(QJsonObject{{"section", "Channel"}, {"text", name}});
            return;
        }
        if (mask->bits == compat::ChannelBit::all) {
            band.channel = -1;
            bands.append(band);
            return;
        }
        for (int speaker = 0; speaker < 8; ++speaker) {
            if (mask->bits & (1u << speaker)) {
                band.channel = speaker;
                bands.append(band);
            }
        }
    };
    const auto appendBand = [&](const compat::EqBand &source, const compat::EqChannel *bank) {
        EqBand band;
        band.frequencyHz = source.freqHz;
        band.gainDb = source.gainDb;
        band.q = source.q.value_or(1.41);
        band.enabled = source.enabled;
        band.channel = bank ? bank->index - 1 : -1;
        switch (source.type) {
        case compat::FilterType::lowshelf: band.type = QStringLiteral("lowShelf"); break;
        case compat::FilterType::highshelf: band.type = QStringLiteral("highShelf"); break;
        case compat::FilterType::lowpass: band.type = QStringLiteral("lowPass"); break;
        case compat::FilterType::highpass: band.type = QStringLiteral("highPass"); break;
        case compat::FilterType::notch: band.type = QStringLiteral("notch"); break;
        case compat::FilterType::bandpass: band.type = QStringLiteral("bandPass"); break;
        case compat::FilterType::allpass: band.type = QStringLiteral("allPass"); break;
        default: band.type = QStringLiteral("peak"); break;
        }
        if (source.bandwidthOctaves)
            band.extra.insert(QStringLiteral("bandwidthOctaves"), *source.bandwidthOctaves);
        addSelected(band, bank && !source.channelMask ? bank->channelMask : source.channelMask);
    };
    for (const compat::EqBand &band : document.bands)
        appendBand(band, nullptr);
    // PeaceParser also exposes the same master bands as graphic points.
    // Only standalone APO/AutoEq GraphicEQ needs conversion into filters.
    QJsonArray points;
    const bool convertGraphic = document.graphicEq && document.sourceFormat != compat::SourceFormat::peace;
    if (convertGraphic) {
        const auto &graphic = *document.graphicEq;
        for (std::size_t i = 0; i < graphic.size(); ++i) {
            const auto &point = graphic[i];
            points.append(QJsonObject{{QStringLiteral("freq"), point.freqHz},
                                      {QStringLiteral("gain"), point.gainDb}});
            EqBand band;
            band.frequencyHz = point.freqHz;
            band.gainDb = point.gainDb;
            if (i > 0 && i + 1 < graphic.size()
                && graphic[i - 1].channelMask == point.channelMask
                && graphic[i + 1].channelMask == point.channelMask) {
                const double ratio = graphic[i + 1].freqHz / graphic[i - 1].freqHz;
                const double bandwidth = std::log2(ratio) * 0.5;
                band.q = std::clamp(1.0 / (2.0 * std::sinh(std::log(2.0) / 2.0 * bandwidth)),
                                    0.1, 20.0);
            } else {
                band.q = 1.41;
            }
            band.extra.insert(QStringLiteral("graphicEqApproximation"), true);
            addSelected(band, point.channelMask);
        }
    }
    int neutralBanks = 0;
    for (const compat::EqChannel &channel : document.channels) {
        if (channel.preampExplicit && channel.preampDb != 0.0) {
            partial = true;
            unsupported.append(QJsonObject{{"section", "General"},
                {"text", QStringLiteral("PreAmp%1=%2").arg(channel.index).arg(channel.preampDb)}});
        }
        // Stock Peace presets repeat the band grid for all eight speakers.
        // Leave the master faders editable. Omit only entirely neutral banks.
        const bool neutral = std::all_of(channel.bands.begin(), channel.bands.end(),
            [](const compat::EqBand &band) {
                return band.type == compat::FilterType::peak && band.gainDb == 0.0;
            });
        if (!document.bands.empty() && neutral) {
            ++neutralBanks;
            continue;
        }
        for (const compat::EqBand &band : channel.bands)
            appendBand(band, &channel);
    }
    if (!error->isEmpty())
        return false;
    if (bands.isEmpty()) {
        *error = QStringLiteral("import contains no usable EQ bands");
        return false;
    }
    if (bands.size() > kMaximumBands) {
        *error = QStringLiteral("import would create %1 bands (maximum %2)")
                     .arg(bands.size()).arg(kMaximumBands);
        return false;
    }
    m_state.bands = bands;
    m_state.preampDb = document.preampDb;
    m_state.preset = QStringLiteral("Custom");
    QJsonObject report{{QStringLiteral("format"), static_cast<int>(document.sourceFormat)},
                       {QStringLiteral("source"), path.isEmpty()
                            ? request.value(QStringLiteral("name")).toString()
                            : path},
                       {QStringLiteral("diagnostics"), diagnostics},
                       {QStringLiteral("unsupported"), unsupported},
                       {QStringLiteral("includes"), includes},
                       {QStringLiteral("metadata"), metadata},
                       {QStringLiteral("partial"), partial}};
    if (neutralBanks)
        report.insert(QStringLiteral("neutralSpeakerBanks"), neutralBanks);
    if (convertGraphic) {
        m_state.extra.insert(QStringLiteral("lastGraphicEq"), points);
        report.insert(QStringLiteral("graphicEqApproximation"),
                      QStringLiteral("GraphicEQ points were converted to minimum-phase peaking bands; "
                                     "original points are preserved in lastGraphicEq."));
    }
    m_state.extra.insert(QStringLiteral("lastImport"), report);
    m_auxiliary.insert(QStringLiteral("import"), report);
    return true;
}

bool ControlServer::exportApo(const QJsonObject &request, QString *error) {
    const bool allowUnsupported = request.value(QStringLiteral("allowUnsupported")).toBool(false);
    int unrepresentable = 0;
    for (const Effect &effect : m_state.effectiveEffects())
        if (effect.type != QStringLiteral("eq"))
            ++unrepresentable;
    if (unrepresentable > 0 && !allowUnsupported) {
        *error = QStringLiteral("this preset has %1 effect(s) that Equalizer APO cannot represent; "
                                "pass allowUnsupported=true to export only the EQ with marked comments")
                     .arg(unrepresentable);
        return false;
    }
    if (m_state.bands.size() > 64) {
        *error = QStringLiteral("Equalizer APO export is limited to 64 filters");
        return false;
    }

    QString text;
    QTextStream stream(&text);
    stream << "# Peacepipe Equalizer APO export\n";
    stream << "Preamp: " << QString::number(m_state.preampDb, 'f', 2) << " dB\n";
    auto writeBand = [&](const EqBand &band) {
        if (!band.enabled)
            stream << "# Disabled filter follows\n";
        QString type = band.type;
        if (type == QStringLiteral("peak"))
            type = QStringLiteral("PK");
        else if (type == QStringLiteral("lowShelf"))
            type = QStringLiteral("LSC");
        else if (type == QStringLiteral("highShelf"))
            type = QStringLiteral("HSC");
        else if (type == QStringLiteral("lowPass"))
            type = QStringLiteral("LP");
        else if (type == QStringLiteral("highPass"))
            type = QStringLiteral("HP");
        else if (type == QStringLiteral("notch"))
            type = QStringLiteral("NO");
        else if (type == QStringLiteral("bandPass"))
            type = QStringLiteral("BP");
        else if (type == QStringLiteral("allPass"))
            type = QStringLiteral("AP");
        stream << "Filter: " << (band.enabled ? "ON " : "OFF ") << type
               << " Fc " << QString::number(band.frequencyHz, 'f', 2)
               << " Hz Gain " << QString::number(band.gainDb, 'f', 2)
               << " dB Q " << QString::number(band.q, 'f', 4) << "\n";
    };
    static const QStringList channelNames{QStringLiteral("L"), QStringLiteral("R"),
        QStringLiteral("C"), QStringLiteral("LFE"), QStringLiteral("RL"),
        QStringLiteral("RR"), QStringLiteral("SL"), QStringLiteral("SR")};
    QVector<EqBand> master;
    QVector<QVector<EqBand>> perChannel(8);
    for (const EqBand &band : m_state.bands) {
        if (band.channel >= 0 && band.channel < 8)
            perChannel[band.channel].append(band);
        else
            master.append(band);
    }
    if (!master.isEmpty()) {
        stream << "Channel: all\n";
        for (const EqBand &band : master)
            writeBand(band);
    }
    for (int channel = 0; channel < perChannel.size(); ++channel) {
        if (perChannel[channel].isEmpty())
            continue;
        stream << "Channel: " << channelNames[channel] << "\n";
        for (const EqBand &band : perChannel[channel])
            writeBand(band);
    }
    const QJsonArray unsupported = m_state.extra.value(QStringLiteral("lastImport"))
                                       .toObject().value(QStringLiteral("unsupported")).toArray();
    if (!unsupported.isEmpty() || unrepresentable > 0) {
        stream << "# The following source constructs/effects were preserved as metadata, not emitted as no-ops:\n";
        for (const QJsonValue &entry : unsupported)
            stream << "# Unsupported: " << entry.toObject().value(QStringLiteral("text")).toString() << "\n";
        for (const Effect &effect : m_state.effectiveEffects())
            if (effect.type != QStringLiteral("eq"))
                stream << "# Unsupported Peacepipe effect: " << effect.type << " (" << effect.id << ")\n";
    }
    const QString path = request.value(QStringLiteral("path")).toString();
    if (!path.isEmpty()) {
        QSaveFile file(path);
        if (!file.open(QIODevice::WriteOnly))
            *error = file.errorString();
        else if (file.write(text.toUtf8()) != text.toUtf8().size() || !file.commit())
            *error = QStringLiteral("could not write APO export");
        if (!error->isEmpty())
            return false;
    }
    m_auxiliary.insert(QStringLiteral("text"), text);
    m_auxiliary.insert(QStringLiteral("unsupportedEffects"), unrepresentable);
    return false; // no state change
}

bool ControlServer::setRoutingIntent(const QJsonObject &request, QString *error) {
    const QJsonObject intent = request.value(QStringLiteral("intent")).toObject();
    if (intent.isEmpty()) {
        *error = QStringLiteral("routing intent object is required");
        return false;
    }
    static const QSet<QString> allowed{QStringLiteral("targetSink"),
                                       QStringLiteral("targetSource"),
                                       QStringLiteral("autoProfiles"),
                                       QStringLiteral("links"),
                                       QStringLiteral("virtualNodes")};
    for (auto it = intent.constBegin(); it != intent.constEnd(); ++it) {
        if (!allowed.contains(it.key())) {
            *error = QStringLiteral("unknown routing intent key: %1").arg(it.key());
            return false;
        }
        if ((it.key() == QStringLiteral("targetSink")
             || it.key() == QStringLiteral("targetSource"))
            && (!it.value().isString() || it.value().toString().size() > 256)) {
            *error = QStringLiteral("invalid routing target");
            return false;
        }
        if (it.key() == QStringLiteral("autoProfiles")) {
            const QJsonArray rules = it.value().toArray();
            if (!it.value().isArray() || rules.size() > 128) {
                *error = QStringLiteral("invalid automatic profile rules");
                return false;
            }
            for (const QJsonValue &value : rules) {
                const QJsonObject rule = value.toObject();
                if (rule.value(QStringLiteral("contains")).toString().size() > 256
                    || rule.value(QStringLiteral("preset")).toString().size() > 128) {
                    *error = QStringLiteral("invalid automatic profile rule");
                    return false;
                }
            }
        }
        if (it.key() == QStringLiteral("links")) {
            const QJsonArray links = it.value().toArray();
            if (!it.value().isArray() || links.size() > 512) {
                *error = QStringLiteral("invalid routing links");
                return false;
            }
            for (const QJsonValue &value : links) {
                const QJsonObject link = value.toObject();
                if (link.value(QStringLiteral("outputName")).toString().isEmpty()
                    || link.value(QStringLiteral("inputName")).toString().isEmpty()
                    || link.value(QStringLiteral("outputName")).toString().size() > 256
                    || link.value(QStringLiteral("inputName")).toString().size() > 256) {
                    *error = QStringLiteral("invalid routing link endpoint");
                    return false;
                }
            }
        }
        if (it.key() == QStringLiteral("virtualNodes")) {
            const QJsonArray nodes = it.value().toArray();
            if (!it.value().isArray() || nodes.size() > 64) {
                *error = QStringLiteral("invalid virtual nodes");
                return false;
            }
            for (const QJsonValue &value : nodes) {
                const QJsonObject node = value.toObject();
                const QString name = node.value(QStringLiteral("name")).toString();
                const int channels = node.value(QStringLiteral("channels")).toInt(2);
                if (!name.startsWith(QStringLiteral("peacepipe.user."))
                    || name.size() > 128 || channels < 1 || channels > 8) {
                    *error = QStringLiteral("invalid virtual node");
                    return false;
                }
            }
        }
    }
    QJsonObject routing = m_state.routing;
    for (auto it = intent.constBegin(); it != intent.constEnd(); ++it)
        routing.insert(it.key(), it.value());
    m_state.routing = routing;
    if (intent.contains("autoProfiles"))
        m_autoProfileApplied.clear();
    return true;
}

bool ControlServer::setBand(const QJsonObject &request, QString *error) {
    int index;
    const auto indexKey = request.contains("band") ? QStringLiteral("band") : QStringLiteral("index");
    if (!intNumber(request, indexKey, &index) || index < 0 || index >= m_state.bands.size()) {
        *error = QStringLiteral("invalid band index");
        return false;
    }

    // Normalize legacy field/value commands, then validate the whole edit on
    // a copy. Dragging a point changes frequency and gain in one undo step.
    auto edit = request;
    if (request.contains("value")) {
        const auto field = request.value("field").toString("gain");
        if (!edit.contains(field))
            edit.insert(field, request.value("value"));
    }
    EqBand band = m_state.bands[index];
    bool ok = false;
    if (edit.contains("type")) {
        static const QStringList types{QStringLiteral("peak"), QStringLiteral("lowShelf"),
            QStringLiteral("highShelf"), QStringLiteral("lowPass"), QStringLiteral("highPass"),
            QStringLiteral("notch"), QStringLiteral("bandPass"), QStringLiteral("allPass")};
        band.type = edit.value("type").toString();
        if (!types.contains(band.type)) {
            *error = QStringLiteral("invalid filter type");
            return false;
        }
    }
    if (edit.contains("enabled")) {
        band.enabled = parseBool(edit.value("enabled"), &ok);
        if (!ok) {
            *error = QStringLiteral("invalid band enabled value");
            return false;
        }
    }
    if (edit.contains("channel")) {
        if (!intNumber(edit, "channel", &band.channel) || band.channel < -1 || band.channel > 7) {
            *error = QStringLiteral("invalid band channel");
            return false;
        }
    }
    if (edit.contains("freq")) {
        const double value = number(edit, "freq", &ok);
        if (!ok || value < 20.0 || value > 20000.0) {
            *error = QStringLiteral("invalid frequency");
            return false;
        }
        band.frequencyHz = std::round(value);
    }
    if (edit.contains("q")) {
        const double value = number(edit, "q", &ok);
        if (!ok || value < 0.1 || value > 20.0) {
            *error = QStringLiteral("invalid Q");
            return false;
        }
        band.q = std::round(value * 100.0) / 100.0;
    }
    if (edit.contains("gain")) {
        const double value = number(edit, "gain", &ok);
        if (!ok) {
            *error = QStringLiteral("invalid gain");
            return false;
        }
        band.gainDb = std::round(std::clamp(value, -12.0, 12.0) * 10.0) / 10.0;
    } else if (!edit.contains("type") && !edit.contains("enabled") && !edit.contains("channel")
               && !edit.contains("freq") && !edit.contains("q")) {
        *error = QStringLiteral("missing band value");
        return false;
    }
    m_state.bands[index] = band;
    m_state.preset = QStringLiteral("Custom");
    return true;
}

bool ControlServer::setPreamp(const QJsonObject &request, QString *error) {
    bool ok = false;
    const double value = number(request, QStringLiteral("value"), &ok);
    if (!ok) {
        *error = QStringLiteral("invalid preamp");
        return false;
    }
    m_state.preampDb = std::round(std::clamp(value, -12.0, 12.0) * 10.0) / 10.0;
    m_state.preset = QStringLiteral("Custom");
    return true;
}

bool ControlServer::setEnabled(const QJsonObject &request, QString *error) {
    bool ok = false;
    const bool value = parseBool(request.value(QStringLiteral("value")), &ok);
    if (!ok) {
        *error = QStringLiteral("invalid enabled value");
        return false;
    }
    m_state.enabled = value;
    return true;
}

bool ControlServer::setPreventClipping(const QJsonObject &request, QString *error) {
    bool ok = false;
    const bool value = parseBool(request.value(QStringLiteral("value")), &ok);
    if (!ok) {
        *error = QStringLiteral("invalid clipping-prevention value");
        return false;
    }
    m_state.preventClipping = value;
    return true;
}

bool ControlServer::scale(const QJsonObject &request, QString *error) {
    bool ok = false;
    const double value = request.contains(QStringLiteral("factor"))
                             ? number(request, QStringLiteral("factor"), &ok)
                             : number(request, QStringLiteral("value"), &ok);
    if (!ok || (value != 0.8 && value != 1.25)) {
        *error = QStringLiteral("scale factor must be 0.8 or 1.25");
        return false;
    }
    for (EqBand &band : m_state.bands)
        band.gainDb = std::round(std::clamp(band.gainDb * value, -12.0, 12.0) * 10.0) / 10.0;
    m_state.preset = QStringLiteral("Custom");
    return true;
}

bool ControlServer::storeSlot(const QJsonObject &request, QString *error) {
    const QString slot = request.value(QStringLiteral("slot")).toString(
        request.value(QStringLiteral("value")).toString());
    if (!QStringList{QStringLiteral("1"), QStringLiteral("2"), QStringLiteral("3"),
                     QStringLiteral("4")}.contains(slot)) {
        *error = QStringLiteral("slot must be 1..4");
        return false;
    }
    QJsonArray bands;
    for (const EqBand &band : m_state.bands)
        bands.append(band.toJson());
    m_state.comparisonSlots.insert(slot, QJsonObject{{QStringLiteral("bands"), bands},
                                           {QStringLiteral("preamp"), m_state.preampDb},
                                           {QStringLiteral("preventClipping"),
                                            m_state.preventClipping}});
    return true;
}

bool ControlServer::recallSlot(const QJsonObject &request, QString *error) {
    const QString slot = request.value(QStringLiteral("slot")).toString(
        request.value(QStringLiteral("value")).toString());
    if (!m_state.comparisonSlots.contains(slot)) {
        *error = QStringLiteral("slot is empty");
        return false;
    }
    const QJsonObject stored = m_state.comparisonSlots.value(slot).toObject();
    const QJsonArray bands = stored.value(QStringLiteral("bands")).toArray();
    QVector<EqBand> restored;
    for (const QJsonValue &value : bands) {
        bool ok = false;
        restored.append(EqBand::fromJson(value.toObject(), &ok));
        if (!ok) {
            *error = QStringLiteral("slot contains an invalid band");
            return false;
        }
    }
    if (restored.isEmpty()) {
        *error = QStringLiteral("slot is empty");
        return false;
    }
    m_state.bands = restored;
    m_state.preampDb = stored.value(QStringLiteral("preamp")).toDouble(m_state.preampDb);
    m_state.preventClipping = stored.value(QStringLiteral("preventClipping")).toBool(false);
    m_state.preset = QStringLiteral("Custom");
    return true;
}

bool ControlServer::setPreset(const QJsonObject &request, QString *error) {
    const QString name = nameArgument(request);
    QJsonObject preset = EqState::builtinPreset(name);
    if (preset.isEmpty())
        preset = m_state.customPresets.value(name).toObject();
    if (preset.isEmpty()) {
        *error = QStringLiteral("unknown preset");
        return false;
    }
    QVector<EqBand> bands = EqState::flat().bands;
    const QJsonArray storedBands = preset.value(QStringLiteral("bands")).toArray();
    if (!storedBands.isEmpty()) {
        bands.clear();
        for (const QJsonValue &value : storedBands) {
            bool ok = false;
            bands.append(EqBand::fromJson(value.toObject(), &ok));
            if (!ok) {
                *error = QStringLiteral("preset contains an invalid band");
                return false;
            }
        }
    }
    const QJsonArray gains = preset.value(QStringLiteral("gains")).toArray();
    for (int i = 0; i < gains.size() && i < bands.size(); ++i)
        bands[i].gainDb = clampFinite(gains[i].toDouble(), -60.0, 60.0);
    m_state.bands = bands;
    m_state.preampDb = clampFinite(preset.value(QStringLiteral("preamp")).toDouble(0.0), -60.0, 60.0);
    m_state.preset = name;
    return true;
}

bool printableName(const QString &name) {
    for (const QChar &character : name)
        if (!character.isPrint())
            return false;
    return true;
}

bool ControlServer::savePreset(const QJsonObject &request, QString *error) {
    const QString name = nameArgument(request).trimmed();
    if (name.isEmpty() || name == QStringLiteral("Custom") || name.size() > 48
        || !printableName(name) || !EqState::builtinPreset(name).isEmpty()) {
        *error = QStringLiteral("invalid or protected preset name");
        return false;
    }
    if (m_state.customPresets.size() >= 256 && !m_state.customPresets.contains(name)) {
        *error = QStringLiteral("custom preset limit reached");
        return false;
    }
    QJsonArray bands;
    QJsonArray gains;
    for (const EqBand &band : m_state.bands) {
        bands.append(band.toJson());
        gains.append(band.gainDb);
    }
    m_state.customPresets.insert(name, QJsonObject{{QStringLiteral("preamp"), m_state.preampDb},
                                                  {QStringLiteral("bands"), bands},
                                                  {QStringLiteral("gains"), gains}});
    m_state.preset = name;
    return true;
}

bool ControlServer::deletePreset(const QJsonObject &request, QString *error) {
    const QString name = nameArgument(request);
    if (!m_state.customPresets.contains(name)) {
        *error = QStringLiteral("not a custom preset");
        return false;
    }
    m_state.customPresets.remove(name);
    if (m_state.preset == name)
        m_state.preset = QStringLiteral("Custom");
    return true;
}

bool ControlServer::reset(const QJsonObject &, QString *) {
    restoreStateObject(EqState::flat().toJson(), true);
    return true;
}

} // namespace peacepipe

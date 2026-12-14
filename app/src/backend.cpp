#include "backend.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QProcess>

Backend::Backend(QObject *parent, bool autoConnect)
    : QObject(parent) {
    connect(&m_ipc, &peacepipe::IpcClient::connectedChanged, this, [this] {
        if (m_ipc.connected())
            setError({});
        emit daemonConnectedChanged();
    });
    connect(&m_ipc, &peacepipe::IpcClient::stateChanged, this, [this] {
        updateState(m_ipc.state());
    });
    connect(&m_ipc, &peacepipe::IpcClient::graphChanged, this, [this] {
        m_graph = m_ipc.graph();
        emit graphChanged();
    });
    connect(&m_ipc, &peacepipe::IpcClient::metersChanged, this, [this] {
        m_meters = m_ipc.meters();
        m_spectrum = m_ipc.spectrum();
        emit metersChanged();
    });
    connect(&m_ipc, &peacepipe::IpcClient::responseReceived, this,
            [this](int, const QJsonObject &response) {
                if (!response.value(QStringLiteral("ok")).toBool(true)) {
                    setError(response.value(QStringLiteral("error")).toString(
                        QStringLiteral("Peacepipe request failed")));
                    return;
                }
                setError({});
                if (response.contains(QStringLiteral("routing"))) {
                    m_routing = response.value(QStringLiteral("routing")).toObject();
                    emit routingChanged();
                }
                if (response.contains(QStringLiteral("presets"))) {
                    m_presetSearchResults = response.value(QStringLiteral("presets")).toArray().toVariantList();
                    emit presetSearchChanged();
                }
            });
    connect(&m_ipc, &peacepipe::IpcClient::errorOccurred, this, &Backend::setError);
    if (autoConnect)
        m_ipc.connectToDaemon();
}

QStringList Backend::presetNames() const {
    QStringList names;
    const QJsonArray values = m_state.value(QStringLiteral("presetNames")).toArray();
    for (const QJsonValue &value : values)
        names.append(value.toString());
    return names;
}

QVariantList Backend::bands() const {
    return m_state.value(QStringLiteral("bands")).toArray().toVariantList();
}

QVariantList Backend::effects() const {
    return m_state.value(QStringLiteral("effects")).toArray().toVariantList();
}

QVariantList Backend::response() const {
    return m_state.value(QStringLiteral("responseDb")).toArray().toVariantList();
}

int Backend::sampleRate() const {
    return m_state.value(QStringLiteral("sampleRate")).toInt(48000);
}

QVariantList Backend::nodes() const {
    return m_graph.value(QStringLiteral("nodes")).toArray().toVariantList();
}

QVariantList Backend::devices() const {
    return m_graph.value(QStringLiteral("devices")).toArray().toVariantList();
}

QVariantList Backend::ports() const {
    return m_graph.value(QStringLiteral("ports")).toArray().toVariantList();
}

QVariantList Backend::links() const {
    return m_graph.value(QStringLiteral("links")).toArray().toVariantList();
}

QVariantMap Backend::snapshots() const {
    return m_state.value(QStringLiteral("snapshots")).toObject().toVariantMap();
}

QString Backend::lastImportReport() const {
    const QJsonObject report = m_state.value(QStringLiteral("lastImport")).toObject();
    return report.isEmpty() ? QString() : QString::fromUtf8(QJsonDocument(report).toJson(QJsonDocument::Indented));
}

void Backend::primaryAction() {
    ++m_count;
    emit countChanged();
    refresh();
}

void Backend::applyEq() {
    m_ipc.request(QStringLiteral("eq.apply"));
}

void Backend::resetMeters() {
    m_ipc.request(QStringLiteral("mixer.resetMeters"));
}

void Backend::startService() {
    if (m_ipc.connected())
        return;
    auto *start = new QProcess(this);
    connect(start, &QProcess::errorOccurred, this, [this, start] {
        setError(start->errorString());
        start->deleteLater();
    });
    connect(start, &QProcess::finished, this, [this, start](int code) {
        if (code && !m_ipc.connected())
            setError(QString::fromUtf8(start->readAllStandardError()).trimmed());
        start->deleteLater();
        refresh();
    });
    start->start(QStringLiteral("systemctl"), {QStringLiteral("--user"), QStringLiteral("start"),
                                               QStringLiteral("peacepipe.service")});
}

void Backend::refresh() {
    if (m_ipc.connected())
        m_ipc.request(QStringLiteral("state.get"), {{QStringLiteral("includeGraph"), true}});
    else
        m_ipc.connectToDaemon();
}

void Backend::setBand(int index, double gainDb) {
    m_ipc.request(QStringLiteral("eq.setBand"),
                  {{QStringLiteral("index"), index}, {QStringLiteral("gain"), gainDb}});
}

void Backend::setBandPoint(int index, double frequencyHz, double gainDb) {
    m_ipc.request(QStringLiteral("eq.setBand"),
                  {{QStringLiteral("index"), index}, {QStringLiteral("freq"), frequencyHz},
                   {QStringLiteral("gain"), gainDb}});
}

void Backend::setFrequency(int index, double frequencyHz) {
    m_ipc.request(QStringLiteral("eq.setBand"),
                  {{QStringLiteral("index"), index},
                   {QStringLiteral("field"), QStringLiteral("freq")},
                   {QStringLiteral("value"), frequencyHz}});
}

void Backend::setQ(int index, double q) {
    m_ipc.request(QStringLiteral("eq.setBand"),
                  {{QStringLiteral("index"), index},
                   {QStringLiteral("field"), QStringLiteral("q")},
                   {QStringLiteral("value"), q}});
}

void Backend::setPreamp(double value) {
    m_ipc.request(QStringLiteral("eq.setPreamp"), {{QStringLiteral("value"), value}});
}

void Backend::startRecording(const QString &folder) {
    m_ipc.request(QStringLiteral("recording.start"), {{QStringLiteral("folder"), folder}});
}

void Backend::stopRecording() {
    m_ipc.request(QStringLiteral("recording.stop"));
}

void Backend::setAdvancedMode(bool advanced) {
    m_ipc.request(QStringLiteral("settings.setMode"),
                  {{QStringLiteral("mode"), advanced ? QStringLiteral("advanced")
                                                     : QStringLiteral("normal")}});
}

void Backend::setEqEnabled(bool enabled) {
    m_ipc.request(QStringLiteral("eq.setEnabled"), {{QStringLiteral("value"), enabled}});
}

void Backend::setPreventClipping(bool enabled) {
    m_ipc.request(QStringLiteral("eq.setPreventClipping"), {{QStringLiteral("value"), enabled}});
}

void Backend::selectPreset(const QString &name) {
    m_ipc.request(QStringLiteral("eq.selectPreset"), {{QStringLiteral("name"), name}});
}

void Backend::savePreset(const QString &name) {
    m_ipc.request(QStringLiteral("eq.savePreset"), {{QStringLiteral("name"), name}});
}

void Backend::deletePreset(const QString &name) {
    m_ipc.request(QStringLiteral("eq.deletePreset"), {{QStringLiteral("name"), name}});
}

void Backend::storeSlot(int slot) {
    m_ipc.request(QStringLiteral("eq.storeSlot"), {{QStringLiteral("slot"), QString::number(slot)}});
}

void Backend::recallSlot(int slot) {
    m_ipc.request(QStringLiteral("eq.recallSlot"), {{QStringLiteral("slot"), QString::number(slot)}});
}

void Backend::scaleBands(double factor) {
    m_ipc.request(QStringLiteral("eq.scale"), {{QStringLiteral("value"), factor}});
}

void Backend::resetFlat() {
    m_ipc.request(QStringLiteral("eq.reset"));
}

void Backend::setNodeVolume(int nodeId, double volume) {
    m_ipc.request(QStringLiteral("mixer.setVolume"),
                  {{QStringLiteral("node"), nodeId}, {QStringLiteral("value"), volume}});
}

void Backend::setNodeChannelVolumes(int nodeId, const QVariantList &volumes) {
    QJsonArray values;
    for (const QVariant &volume : volumes)
        values.append(volume.toDouble());
    m_ipc.request(QStringLiteral("mixer.setChannelVolumes"),
                  {{QStringLiteral("node"), nodeId}, {QStringLiteral("values"), values}});
}

void Backend::setNodeMuted(int nodeId, bool muted) {
    m_ipc.request(QStringLiteral("mixer.setMute"),
                  {{QStringLiteral("node"), nodeId}, {QStringLiteral("muted"), muted}});
}

void Backend::setDefaultSink(int nodeId) {
    m_ipc.request(QStringLiteral("mixer.setDefaultSink"), {{QStringLiteral("node"), nodeId}});
}

void Backend::setDefaultSource(int nodeId) {
    m_ipc.request(QStringLiteral("mixer.setDefaultSource"), {{QStringLiteral("node"), nodeId}});
}

void Backend::moveStream(int streamNodeId, int targetNodeId) {
    m_ipc.request(QStringLiteral("mixer.moveStream"),
                  {{QStringLiteral("node"), streamNodeId},
                   {QStringLiteral("target"), targetNodeId}});
}

void Backend::setRoutingEnabled(bool enabled) {
    m_ipc.request(QStringLiteral("routing.setEnabled"), {{QStringLiteral("enabled"), enabled}});
}

void Backend::setBandType(int index, const QString &type) {
    m_ipc.request(QStringLiteral("eq.setBand"),
                  {{QStringLiteral("index"), index},
                   {QStringLiteral("field"), QStringLiteral("type")},
                   {QStringLiteral("value"), type}});
}

void Backend::setBandEnabled(int index, bool enabled) {
    m_ipc.request(QStringLiteral("eq.setBand"),
                  {{QStringLiteral("index"), index},
                   {QStringLiteral("field"), QStringLiteral("enabled")},
                   {QStringLiteral("value"), enabled}});
}

void Backend::setBandChannel(int index, int channel) {
    m_ipc.request(QStringLiteral("eq.setBand"),
                  {{QStringLiteral("index"), index},
                   {QStringLiteral("field"), QStringLiteral("channel")},
                   {QStringLiteral("value"), channel}});
}

void Backend::addBand(int index, double frequencyHz, double gainDb, double q,
                      const QString &type) {
    m_ipc.request(QStringLiteral("eq.addBand"),
                  {{QStringLiteral("index"), index},
                   {QStringLiteral("freq"), frequencyHz},
                   {QStringLiteral("gain"), gainDb},
                   {QStringLiteral("q"), q},
                   {QStringLiteral("type"), type}});
}

void Backend::removeBand(int index) {
    m_ipc.request(QStringLiteral("eq.removeBand"), {{QStringLiteral("index"), index}});
}

void Backend::setBandLayout(int count) {
    m_ipc.request(QStringLiteral("eq.setLayout"), {{QStringLiteral("count"), count}});
}

void Backend::setHeadroomMode(const QString &mode) {
    m_ipc.request(QStringLiteral("eq.setHeadroomMode"), {{QStringLiteral("mode"), mode}});
}

void Backend::addEffect(const QString &type) {
    m_ipc.request(QStringLiteral("effects.add"), {{QStringLiteral("type"), type}});
}

void Backend::removeEffect(const QString &id) {
    m_ipc.request(QStringLiteral("effects.remove"), {{QStringLiteral("id"), id}});
}

void Backend::moveEffect(const QString &id, int index) {
    m_ipc.request(QStringLiteral("effects.move"),
                  {{QStringLiteral("id"), id}, {QStringLiteral("index"), index}});
}

void Backend::setEffectEnabled(const QString &id, bool enabled) {
    m_ipc.request(QStringLiteral("effects.setEnabled"),
                  {{QStringLiteral("id"), id}, {QStringLiteral("enabled"), enabled}});
}

void Backend::setEffectParam(const QString &id, const QString &key,
                             const QVariant &value) {
    m_ipc.request(QStringLiteral("effects.setParam"),
                  {{QStringLiteral("id"), id},
                   {QStringLiteral("key"), key},
                   {QStringLiteral("value"), QJsonValue::fromVariant(value)}});
}

void Backend::setEffectParams(const QString &id, const QVariantMap &params) {
    m_ipc.request(QStringLiteral("effects.setParams"),
                  {{QStringLiteral("id"), id},
                   {QStringLiteral("params"), QJsonObject::fromVariantMap(params)}});
}

void Backend::setConvolutionIr(const QString &id, const QString &path) {
    m_ipc.request(QStringLiteral("effects.setConvolutionIr"),
                  {{QStringLiteral("id"), id}, {QStringLiteral("path"), path}});
}

void Backend::saveSnapshot(const QString &name) {
    m_ipc.request(QStringLiteral("snapshots.save"), {{QStringLiteral("name"), name}});
}

void Backend::recallSnapshot(const QString &name) {
    m_ipc.request(QStringLiteral("snapshots.recall"), {{QStringLiteral("name"), name}});
}

void Backend::deleteSnapshot(const QString &name) {
    m_ipc.request(QStringLiteral("snapshots.delete"), {{QStringLiteral("name"), name}});
}

void Backend::undo() {
    m_ipc.request(QStringLiteral("eq.undo"));
}

void Backend::redo() {
    m_ipc.request(QStringLiteral("eq.redo"));
}

void Backend::setPresetFavorite(const QString &name, bool favorite) {
    m_ipc.request(QStringLiteral("presets.favorite"),
                  {{QStringLiteral("name"), name}, {QStringLiteral("favorite"), favorite}});
}

void Backend::setPresetTags(const QString &name, const QStringList &tags) {
    QJsonArray values;
    for (const QString &tag : tags)
        values.append(tag);
    m_ipc.request(QStringLiteral("presets.setTags"),
                  {{QStringLiteral("name"), name}, {QStringLiteral("tags"), values}});
}

void Backend::searchPresets(const QString &query, const QString &tag) {
    m_ipc.request(QStringLiteral("presets.search"),
                  {{QStringLiteral("query"), query}, {QStringLiteral("tag"), tag}});
}

void Backend::importFile(const QString &path, bool allowPartial) {
    m_ipc.request(QStringLiteral("import.file"),
                  {{QStringLiteral("path"), path}, {QStringLiteral("allowPartial"), allowPartial}});
}

void Backend::importText(const QString &name, const QString &text, bool allowPartial) {
    m_ipc.request(QStringLiteral("import.text"),
                  {{QStringLiteral("name"), name},
                   {QStringLiteral("text"), text},
                   {QStringLiteral("allowPartial"), allowPartial}});
}

void Backend::exportApo(const QString &path) {
    m_ipc.request(QStringLiteral("export.apo"), {{QStringLiteral("path"), path}});
}

void Backend::importEasyEffects(const QString &path, bool apply) {
    m_ipc.request(QStringLiteral("migration.easyEffects"),
                  {{QStringLiteral("path"), path}, {QStringLiteral("apply"), apply}});
}

void Backend::importPeaceAutomation(const QString &path, bool apply) {
    m_ipc.request(QStringLiteral("migration.peaceAutomation"),
                  {{QStringLiteral("path"), path}, {QStringLiteral("apply"), apply}});
}

void Backend::setDeviceProfile(int deviceId, int index, bool save) {
    m_ipc.request(QStringLiteral("devices.setProfile"),
                  {{QStringLiteral("device"), deviceId},
                   {QStringLiteral("index"), index},
                   {QStringLiteral("save"), save}});
}

void Backend::setDeviceRoute(int deviceId, int index, const QString &direction, bool save, int node) {
    m_ipc.request(QStringLiteral("devices.setRoute"),
                  {{QStringLiteral("device"), deviceId},
                   {QStringLiteral("node"), node},
                   {QStringLiteral("index"), index},
                   {QStringLiteral("direction"), direction},
                   {QStringLiteral("selectOutput"), direction == QStringLiteral("output")},
                   {QStringLiteral("save"), save}});
}

void Backend::connectLink(int outputNode, int inputNode, const QString &outputPort,
                          const QString &inputPort) {
    m_ipc.request(QStringLiteral("routing.connect"),
                  {{QStringLiteral("outputNode"), outputNode},
                   {QStringLiteral("inputNode"), inputNode},
                   {QStringLiteral("outputPort"), outputPort},
                   {QStringLiteral("inputPort"), inputPort}});
}

void Backend::connectLinkWithFlags(int outputNode, int inputNode,
                                   const QString &outputPort,
                                   const QString &inputPort, bool exclusive,
                                   bool pin, bool active) {
    m_ipc.request(QStringLiteral("routing.connect"),
                  {{QStringLiteral("outputNode"), outputNode},
                   {QStringLiteral("inputNode"), inputNode},
                   {QStringLiteral("outputPort"), outputPort},
                   {QStringLiteral("inputPort"), inputPort},
                   {QStringLiteral("exclusive"), exclusive},
                   {QStringLiteral("pin"), pin},
                   {QStringLiteral("active"), active}});
}

void Backend::setAutoProfiles(const QVariantList &rules) {
    m_ipc.request(QStringLiteral("profiles.setAutoProfiles"),
                  {{QStringLiteral("rules"), QJsonArray::fromVariantList(rules)}});
}

void Backend::disconnectLink(int linkId) {
    m_ipc.request(QStringLiteral("routing.disconnect"), {{QStringLiteral("link"), linkId}});
}

void Backend::disconnectNode(int nodeId) {
    m_ipc.request(QStringLiteral("routing.disconnectNode"), {{QStringLiteral("node"), nodeId}});
}

void Backend::createVirtualSink(const QString &name, const QString &description, int channels) {
    m_ipc.request(QStringLiteral("routing.createVirtualSink"),
                  {{QStringLiteral("name"), name},
                   {QStringLiteral("description"), description},
                   {QStringLiteral("channels"), channels}});
}

void Backend::createVirtualSource(const QString &name, const QString &description, int channels) {
    m_ipc.request(QStringLiteral("routing.createVirtualSource"),
                  {{QStringLiteral("name"), name},
                   {QStringLiteral("description"), description},
                   {QStringLiteral("channels"), channels}});
}

void Backend::destroyVirtualNode(int nodeId) {
    m_ipc.request(QStringLiteral("routing.destroyVirtual"), {{QStringLiteral("node"), nodeId}});
}

void Backend::setClock(int rate, int quantum, int minQuantum, int maxQuantum) {
    m_ipc.request(QStringLiteral("settings.setClock"),
                  {{QStringLiteral("rate"), rate},
                   {QStringLiteral("quantum"), quantum},
                   {QStringLiteral("minQuantum"), minQuantum},
                   {QStringLiteral("maxQuantum"), maxQuantum}});
}

void Backend::setNodeLatency(int nodeId, int latencyNs) {
    m_ipc.request(QStringLiteral("node.setLatency"),
                  {{QStringLiteral("node"), nodeId}, {QStringLiteral("ns"), latencyNs}});
}

void Backend::setRoutingIntent(const QVariantMap &intent) {
    m_ipc.request(QStringLiteral("routing.setIntent"),
                  {{QStringLiteral("intent"), QJsonObject::fromVariantMap(intent)}});
}

void Backend::updateState(const QJsonObject &state) {
    if (m_state == state)
        return;
    m_state = state;
    m_revision = state.value(QStringLiteral("revision")).toInt();
    if (state.contains(QStringLiteral("meters")))
        m_meters = state.value(QStringLiteral("meters")).toArray().toVariantList();
    if (state.contains(QStringLiteral("spectrum")))
        m_spectrum = state.value(QStringLiteral("spectrum")).toArray().toVariantList();
    if (state.contains(QStringLiteral("routing"))) {
        m_routing = state.value(QStringLiteral("routing")).toObject();
        emit routingChanged();
    }
    emit stateChanged();
}

void Backend::setError(const QString &error) {
    if (m_lastError == error)
        return;
    m_lastError = error;
    emit errorChanged();
}
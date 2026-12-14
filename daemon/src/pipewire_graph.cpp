#include "pipewire_graph.h"
#include "channel_layout.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMetaObject>
#include <QSet>
#include <QVector>

#include <spa/debug/types.h>
#include <spa/param/audio/format.h>
#include <spa/param/audio/raw.h>
#include <spa/param/latency-utils.h>
#include <spa/param/profile.h>
#include <spa/param/route.h>
#include <spa/param/props.h>
#include <spa/param/props-types.h>
#include <spa/pod/builder.h>
#include <spa/pod/iter.h>
#include <spa/pod/parser.h>
#include <spa/pod/pod.h>
#include <spa/utils/result.h>
#include <spa/utils/type-info.h>

#include <pipewire/extensions/metadata.h>
#include <pipewire/keys.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstring>

namespace peacepipe {
namespace {
QString dictValue(const spa_dict *dict, const char *key) {
    if (!dict)
        return {};
    const char *value = spa_dict_lookup(dict, key);
    return value ? QString::fromUtf8(value) : QString();
}

QJsonObject dictToJson(const spa_dict *dict) {
    QJsonObject result;
    if (!dict)
        return result;
    const spa_dict_item *item = nullptr;
    spa_dict_for_each(item, dict)
        result.insert(QString::fromUtf8(item->key), QString::fromUtf8(item->value ? item->value : ""));
    return result;
}

bool isAudioNode(const GraphNode &node) {
    return node.mediaClass.contains(QStringLiteral("Audio"), Qt::CaseInsensitive);
}

const spa_type_info *propertyTypeInfo(uint32_t objectType) {
    if (objectType == SPA_TYPE_OBJECT_ParamProfile)
        return spa_type_param_profile;
    if (objectType == SPA_TYPE_OBJECT_ParamRoute)
        return spa_type_param_route;
    if (objectType == SPA_TYPE_OBJECT_Props)
        return spa_type_props;
    return nullptr;
}

QString propertyShortName(uint32_t objectType, uint32_t key) {
    const spa_type_info *info = propertyTypeInfo(objectType);
    const char *name = info ? spa_debug_type_find_short_name(info, key) : nullptr;
    if (name && *name)
        return QString::fromUtf8(name).section(':', 0, 0);
    return QString::number(key);
}

const spa_type_info *propertyInfo(uint32_t objectType, uint32_t key) {
    const spa_type_info *info = propertyTypeInfo(objectType);
    if (!info)
        return nullptr;
    for (int i = 0; info[i].name; ++i)
        if (info[i].type == key)
            return &info[i];
    return nullptr;
}

QJsonValue podValue(const spa_pod *pod, uint32_t objectType = 0, uint32_t propertyKey = 0);

QJsonValue podObjectValue(const spa_pod *pod) {
    const auto *object = reinterpret_cast<const spa_pod_object *>(pod);
    if (!object)
        return {};
    QJsonObject result;
    result.insert(QStringLiteral("_objectType"),
                  QString::fromUtf8(spa_debug_type_find_short_name(SPA_TYPE_ROOT,
                                                                  object->body.type)));
    spa_pod_prop *property = nullptr;
    SPA_POD_OBJECT_FOREACH(object, property) {
        if (!property)
            continue;
        const QString key = propertyShortName(object->body.type, property->key);
        result.insert(key, podValue(&property->value, object->body.type, property->key));
    }
    return result;
}

QJsonValue podValue(const spa_pod *pod, uint32_t objectType, uint32_t propertyKey) {
    if (!pod)
        return {};
    switch (SPA_POD_TYPE(pod)) {
    case SPA_TYPE_None:
        return QJsonValue(QJsonValue::Null);
    case SPA_TYPE_Bool: {
        bool value = false;
        return spa_pod_get_bool(pod, &value) == 0 ? QJsonValue(value) : QJsonValue();
    }
    case SPA_TYPE_Id: {
        uint32_t value = 0;
        if (spa_pod_get_id(pod, &value) != 0)
            return {};
        const spa_type_info *property = propertyInfo(objectType, propertyKey);
        const char *name = property && property->values
                               ? spa_debug_type_find_short_name(property->values, value)
                               : nullptr;
        return name ? QJsonValue(QString::fromUtf8(name)) : QJsonValue(static_cast<qint64>(value));
    }
    case SPA_TYPE_Int: {
        int32_t value = 0;
        return spa_pod_get_int(pod, &value) == 0 ? QJsonValue(value) : QJsonValue();
    }
    case SPA_TYPE_Long: {
        int64_t value = 0;
        return spa_pod_get_long(pod, &value) == 0
                   ? QJsonValue(static_cast<qint64>(value))
                   : QJsonValue();
    }
    case SPA_TYPE_Float: {
        float value = 0;
        return spa_pod_get_float(pod, &value) == 0 ? QJsonValue(value) : QJsonValue();
    }
    case SPA_TYPE_Double: {
        double value = 0;
        return spa_pod_get_double(pod, &value) == 0 ? QJsonValue(value) : QJsonValue();
    }
    case SPA_TYPE_String: {
        const char *value = nullptr;
        return spa_pod_get_string(pod, &value) == 0 && value
                   ? QJsonValue(QString::fromUtf8(value))
                   : QJsonValue();
    }
    case SPA_TYPE_Array: {
        uint32_t count = 0;
        const void *data = spa_pod_get_array(pod, &count);
        const uint32_t childType = SPA_POD_ARRAY_VALUE_TYPE(pod);
        QJsonArray array;
        if (!data)
            return array;
        const auto *bytes = static_cast<const uint8_t *>(data);
        for (uint32_t i = 0; i < count; ++i) {
            switch (childType) {
            case SPA_TYPE_Int:
                array.append(reinterpret_cast<const int32_t *>(bytes)[i]);
                break;
            case SPA_TYPE_Id:
                array.append(static_cast<qint64>(reinterpret_cast<const uint32_t *>(bytes)[i]));
                break;
            case SPA_TYPE_Float:
                array.append(reinterpret_cast<const float *>(bytes)[i]);
                break;
            case SPA_TYPE_Double:
                array.append(reinterpret_cast<const double *>(bytes)[i]);
                break;
            case SPA_TYPE_Bool:
                array.append(reinterpret_cast<const int32_t *>(bytes)[i] != 0);
                break;
            default:
                break;
            }
        }
        return array;
    }
    case SPA_TYPE_Object:
        return podObjectValue(pod);
    case SPA_TYPE_Struct: {
        QJsonArray array;
        const spa_pod *child = nullptr;
        SPA_POD_STRUCT_FOREACH(pod, child)
            array.append(podValue(child, objectType, propertyKey));
        return array;
    }
    case SPA_TYPE_Fraction: {
        spa_fraction value{};
        if (spa_pod_get_fraction(pod, &value) == 0)
            return QJsonObject{{QStringLiteral("num"), static_cast<qint64>(value.num)},
                               {QStringLiteral("denom"), static_cast<qint64>(value.denom)}};
        return {};
    }
    case SPA_TYPE_Rectangle: {
        spa_rectangle value{};
        if (spa_pod_get_rectangle(pod, &value) == 0)
            return QJsonObject{{QStringLiteral("width"), static_cast<qint64>(value.width)},
                               {QStringLiteral("height"), static_cast<qint64>(value.height)}};
        return {};
    }
    default:
        return {};
    }
}

QString linkStateName(pw_link_state state) {
    const char *name = pw_link_state_as_string(state);
    return name ? QString::fromUtf8(name) : QStringLiteral("unknown");
}

} // namespace

struct PipeWireGraph::NodeProxy {
    PipeWireGraph *graph = nullptr;
    uint32_t id = 0;
    pw_node *proxy = nullptr;
    GraphNode nodeInfo;
    spa_hook listener{};
};

struct PipeWireGraph::MetadataProxy {
    PipeWireGraph *graph = nullptr;
    uint32_t id = 0;
    pw_metadata *proxy = nullptr;
    QString name;
    bool publishesDefaults = false;
    spa_hook listener{};
};

struct PipeWireGraph::PortProxy {
    PipeWireGraph *graph = nullptr;
    uint32_t id = 0;
    pw_port *proxy = nullptr;
    GraphPort info;
    spa_hook listener{};
};

struct PipeWireGraph::LinkProxy {
    PipeWireGraph *graph = nullptr;
    uint32_t id = 0;
    pw_link *proxy = nullptr;
    GraphLink info;
    spa_hook listener{};
};

struct PipeWireGraph::DeviceProxy {
    PipeWireGraph *graph = nullptr;
    uint32_t id = 0;
    pw_device *proxy = nullptr;
    GraphDevice info;
    QHash<uint32_t, uint32_t> paramFlags;
    QJsonObject currentProfile;
    QJsonObject currentRoute;
    spa_hook listener{};
};

namespace {
struct VirtualProxy {
    PipeWireGraph *graph = nullptr;
    pw_proxy *proxy = nullptr;
    bool source = false;
    spa_hook listener{};
};

void onVirtualBound(void *data, uint32_t id) {
    auto *virtualProxy = static_cast<VirtualProxy *>(data);
    if (!virtualProxy)
        return;
    if (virtualProxy->graph) {
        PipeWireGraph *graph = virtualProxy->graph;
        pw_proxy *proxy = virtualProxy->proxy;
        QMetaObject::invokeMethod(graph, [graph, proxy, id] {
            graph->virtualProxyBound(id, proxy);
        }, Qt::QueuedConnection);
    }
}

void onVirtualRemoved(void *data) {
    auto *virtualProxy = static_cast<VirtualProxy *>(data);
    if (!virtualProxy)
        return;
    if (virtualProxy->graph) {
        PipeWireGraph *graph = virtualProxy->graph;
        pw_proxy *proxy = virtualProxy->proxy;
        QMetaObject::invokeMethod(graph, [graph, proxy] {
            graph->virtualProxyRemoved(proxy);
        }, Qt::QueuedConnection);
    }
}

void onVirtualDestroyed(void *data) {
    auto *virtualProxy = static_cast<VirtualProxy *>(data);
    if (!virtualProxy)
        return;
    if (virtualProxy->graph) {
        PipeWireGraph *graph = virtualProxy->graph;
        pw_proxy *proxy = virtualProxy->proxy;
        QMetaObject::invokeMethod(graph, [graph, proxy] {
            graph->virtualProxyRemoved(proxy);
        }, Qt::QueuedConnection);
    }
    delete virtualProxy;
}
struct FactoryLinkProxy {
    PipeWireGraph *graph = nullptr;
    pw_proxy *proxy = nullptr;
    uint32_t id = 0;
    spa_hook listener{};
};

void onLinkFactoryBound(void *data, uint32_t id) {
    auto *link = static_cast<FactoryLinkProxy *>(data);
    if (!link)
        return;
    link->id = id;
    if (link->graph) {
        PipeWireGraph *graph = link->graph;
        pw_proxy *proxy = link->proxy;
        QMetaObject::invokeMethod(graph, [graph, proxy, id] {
            graph->linkProxyBound(id, proxy);
        }, Qt::QueuedConnection);
    }
}

void onLinkFactoryRemoved(void *data) {
    auto *link = static_cast<FactoryLinkProxy *>(data);
    if (!link)
        return;
    if (link->graph) {
        PipeWireGraph *graph = link->graph;
        pw_proxy *proxy = link->proxy;
        QMetaObject::invokeMethod(graph, [graph, proxy] {
            graph->linkProxyRemoved(proxy);
        }, Qt::QueuedConnection);
    }
}

void onLinkFactoryDestroyed(void *data) {
    auto *link = static_cast<FactoryLinkProxy *>(data);
    if (!link)
        return;
    if (link->graph) {
        PipeWireGraph *graph = link->graph;
        pw_proxy *proxy = link->proxy;
        QMetaObject::invokeMethod(graph, [graph, proxy] {
            graph->linkProxyRemoved(proxy);
        }, Qt::QueuedConnection);
    }
    delete link;
}
} // namespace

int GraphNode::profileDevice() const {
    bool ok = false;
    const auto value = properties.value("card.profile.device").toVariant().toInt(&ok);
    return ok ? value : -1;
}

void GraphNode::setChannelLevels(const QJsonArray &levels) {
    if (levels.isEmpty())
        return;
    channelVolumes = levels;
    channels = int(levels.size());
    volume = 0;
    for (const auto &level : levels)
        volume = std::max(volume, level.toDouble());
}

QVector<double> GraphNode::levelsAtVolume(double level) const {
    // Preserve balance and silent channels, particularly when removing a
    // boost. No channel should get louder when reducing the master.
    QVector<double> levels(std::clamp(channels, 1, int(SPA_AUDIO_MAX_CHANNELS)), level);
    if (volume > 0 && channelVolumes.size() == levels.size())
        for (int i = 0; i < levels.size(); ++i)
            levels[i] *= channelVolumes[i].toDouble() / volume;
    return levels;
}

bool GraphNode::isPeacepipe() const {
    return name.startsWith(QStringLiteral("peacepipe."))
           || properties.value(QStringLiteral("peacepipe.owner")).toString() == QStringLiteral("true");
}

bool GraphNode::isForeignProcessor() const {
    const QString lower = name.toLower();
    return lower.contains(QStringLiteral("easyeffects"))
           || lower.contains(QStringLiteral("pulseeffects"))
           || lower.contains(QStringLiteral("jamesdsp"))
           || lower.contains(QStringLiteral("equalizer_apo"))
           || lower.contains(QStringLiteral("filter-chain"));
}

bool GraphNode::canRoute(bool playback) const {
    return id != 0 && !name.isEmpty() && (playback ? isSink : isSource)
           && !isStream && !isPeacepipe() && !isForeignProcessor();
}

QJsonObject GraphNode::toJson() const {
    QJsonObject object = properties;
    object.insert(QStringLiteral("id"), static_cast<qint64>(id));
    object.insert(QStringLiteral("serial"), serial);
    object.insert(QStringLiteral("name"), name);
    object.insert(QStringLiteral("description"), description);
    object.insert(QStringLiteral("mediaClass"), mediaClass);
    object.insert(QStringLiteral("applicationName"), applicationName);
    object.insert(QStringLiteral("deviceName"), deviceName);
    object.insert(QStringLiteral("deviceId"), deviceId);
    object.insert(QStringLiteral("deviceSerial"), deviceSerial);
    object.insert(QStringLiteral("isStream"), isStream);
    object.insert(QStringLiteral("isSink"), isSink);
    object.insert(QStringLiteral("isSource"), isSource);
    object.insert(QStringLiteral("isVirtual"), isVirtual);
    object.insert(QStringLiteral("volume"), volume);
    object.insert(QStringLiteral("muted"), muted);
    object.insert(QStringLiteral("sampleRate"), sampleRate);
    object.insert(QStringLiteral("channels"), channels);
    object.insert(QStringLiteral("channelVolumes"), channelVolumes);
    object.insert(QStringLiteral("channelNames"), channelNames);
    return object;
}

QJsonObject GraphPort::toJson() const {
    QJsonObject object = properties;
    object.insert(QStringLiteral("id"), static_cast<qint64>(id));
    object.insert(QStringLiteral("nodeId"), static_cast<qint64>(nodeId));
    object.insert(QStringLiteral("name"), name);
    object.insert(QStringLiteral("direction"), direction);
    object.insert(QStringLiteral("channel"), channel);
    object.insert(QStringLiteral("format"), format);
    return object;
}

QJsonObject GraphLink::toJson() const {
    QJsonObject object = properties;
    object.insert(QStringLiteral("id"), static_cast<qint64>(id));
    object.insert(QStringLiteral("outputNode"), static_cast<qint64>(outputNode));
    object.insert(QStringLiteral("inputNode"), static_cast<qint64>(inputNode));
    object.insert(QStringLiteral("outputPort"), static_cast<qint64>(outputPort));
    object.insert(QStringLiteral("inputPort"), static_cast<qint64>(inputPort));
    object.insert(QStringLiteral("state"), state);
    object.insert(QStringLiteral("peacepipeOwned"), peacepipeOwned);
    object.insert(QStringLiteral("passive"), passive);
    return object;
}

// Follow WirePlumber's mixer API. A card may keep separate levels and
// mute state for the speaker and headphone ports of one ALSA sink.
QJsonObject GraphDevice::mixerRoute(const GraphNode &node) const {
    if (!id || node.isStream || node.deviceId != QString::number(id))
        return {};
    const auto route = activeRoutes.value(node.profileDevice());
    const auto props = route.value("props").toObject();
    if (route.value("index").toInt(-1) < 0 || !props.value("mute").isBool()
        || props.value("channelVolumes").toArray().isEmpty())
        return {};
    return route;
}

GraphNode GraphDevice::mixerNode(GraphNode node) const {
    const auto props = mixerRoute(node).value("props").toObject();
    if (!props.isEmpty()) {
        node.setChannelLevels(props.value("channelVolumes").toArray());
        node.muted = props.value("mute").toBool();
        if (props.contains("channelMap"))
            node.channelNames = props.value("channelMap").toArray();
    }
    return node;
}

QJsonArray GraphDevice::selectableRoutes(const QHash<uint32_t, GraphNode> &nodes) const {
    // ALSA ACP addresses a jack by route index AND card.profile.device.
    // The global PipeWire device id identifies the card, not that endpoint.
    QJsonArray result;
    const int profile = properties.value("currentProfile").toObject().value("index").toInt(-1);
    for (const auto &entry : routes) {
        const auto route = entry.toObject();
        const int index = route.value("index").toInt(-1);
        const auto profiles = route.value("profiles").toArray();
        const auto devices = route.value("devices").toArray();
        const auto direction = route.value("direction").toString().toLower();
        if (index < 0 || (direction != "input" && direction != "output")
            || (profile >= 0 && !profiles.isEmpty() && !profiles.contains(profile)))
            continue;
        for (const auto &node : nodes) {
            if (node.isStream || node.deviceId != QString::number(id)
                || !(direction == "output" ? node.isSink : node.isSource))
                continue;
            const int endpoint = node.profileDevice();
            if (endpoint < 0 || (!devices.isEmpty() && !devices.contains(endpoint)))
                continue;
            const bool active = activeRoutes.value(endpoint).value("index").toInt(-1) == index;
            if (!active && route.value("available").toString().compare("no", Qt::CaseInsensitive) == 0)
                continue;
            result.append(QJsonObject{{"index", index}, {"node", int(node.id)},
                                      {"device", endpoint}, {"direction", direction},
                                      {"active", active}, {"name", route.value("name")},
                                      {"description", route.value("description").toString(
                                                          route.value("name").toString())}});
        }
    }
    return result;
}

QJsonObject GraphDevice::toJson() const {
    QJsonObject object = properties;
    object.insert(QStringLiteral("id"), static_cast<qint64>(id));
    object.insert(QStringLiteral("name"), name);
    object.insert(QStringLiteral("description"), description);
    object.insert(QStringLiteral("api"), api);
    object.insert(QStringLiteral("bus"), bus);
    object.insert(QStringLiteral("formFactor"), formFactor);
    object.insert(QStringLiteral("isBluetooth"), isBluetooth);
    object.insert(QStringLiteral("profiles"), profiles);
    object.insert(QStringLiteral("routes"), routes);
    return object;
}

PipeWireGraph::PipeWireGraph(QObject *parent)
    : QObject(parent) {
    pw_init(nullptr, nullptr);
    connect(this, &PipeWireGraph::coreErrorQueued,
            this, &PipeWireGraph::handleCoreError, Qt::QueuedConnection);
}

PipeWireGraph::~PipeWireGraph() {
    // No reconnect/routing callbacks may run while the rest of the daemon is
    // being destroyed.
    QObject::disconnect(this, nullptr, nullptr, nullptr);
    stop();
    pw_deinit();
}

bool PipeWireGraph::start(QString *error) {
    if (m_loop)
        return true;
    m_stopping = false;
    m_loop = pw_thread_loop_new("peacepipe", nullptr);
    if (!m_loop) {
        if (error)
            *error = QStringLiteral("could not create PipeWire loop");
        return false;
    }
    m_context = pw_context_new(pw_thread_loop_get_loop(m_loop), nullptr, 0);
    if (!m_context) {
        if (error)
            *error = QStringLiteral("could not create PipeWire context");
        stop();
        return false;
    }
    if (pw_thread_loop_start(m_loop) < 0) {
        if (error)
            *error = QStringLiteral("could not start PipeWire thread");
        stop();
        return false;
    }

    pw_thread_loop_lock(m_loop);
    m_core = pw_context_connect(m_context, nullptr, 0);
    if (!m_core) {
        pw_thread_loop_unlock(m_loop);
        if (error)
            *error = QStringLiteral("could not connect to PipeWire");
        stop();
        return false;
    }
    static const pw_core_events coreEvents = [] {
        pw_core_events e{};
        e.version = PW_VERSION_CORE_EVENTS;
        e.error = &PipeWireGraph::onCoreError;
        return e;
    }();
    pw_core_add_listener(m_core, &m_coreListener, &coreEvents, this);
    m_registry = pw_core_get_registry(m_core, PW_VERSION_REGISTRY, 0);
    static const pw_registry_events registryEvents = {
        .version = PW_VERSION_REGISTRY_EVENTS,
        .global = &PipeWireGraph::onRegistryGlobal,
        .global_remove = &PipeWireGraph::onRegistryGlobalRemove,
    };
    pw_registry_add_listener(m_registry, &m_registryListener, &registryEvents, this);
    pw_thread_loop_unlock(m_loop);

    m_connected = true;
    emit connectedChanged();
    return true;
}

void PipeWireGraph::stop() {
    if (!m_loop)
        return;
    m_stopping = true;
    m_epoch.fetch_add(1, std::memory_order_acq_rel);
    pw_thread_loop_lock(m_loop);
    for (pw_proxy *proxy : m_linkFactoryProxies.keys())
        if (proxy && m_core)
            pw_core_destroy(m_core, proxy);
    m_linkFactoryProxies.clear();
    for (pw_proxy *proxy : m_virtualNodes.keys())
        if (proxy && m_core)
            pw_core_destroy(m_core, proxy);
    m_virtualNodes.clear();
    const auto proxies = m_proxies;
    m_proxies.clear();
    for (NodeProxy *proxy : proxies) {
        if (!proxy)
            continue;
        spa_hook_remove(&proxy->listener);
        if (proxy->proxy)
            pw_proxy_destroy(reinterpret_cast<pw_proxy *>(proxy->proxy));
        delete proxy;
    }
    const auto ports = m_portProxies;
    m_portProxies.clear();
    for (PortProxy *proxy : ports) {
        if (!proxy)
            continue;
        spa_hook_remove(&proxy->listener);
        if (proxy->proxy)
            pw_proxy_destroy(reinterpret_cast<pw_proxy *>(proxy->proxy));
        delete proxy;
    }
    const auto links = m_linkProxies;
    m_linkProxies.clear();
    for (LinkProxy *proxy : links) {
        if (!proxy)
            continue;
        spa_hook_remove(&proxy->listener);
        if (proxy->proxy)
            pw_proxy_destroy(reinterpret_cast<pw_proxy *>(proxy->proxy));
        delete proxy;
    }
    const auto devices = m_deviceProxies;
    m_deviceProxies.clear();
    for (DeviceProxy *proxy : devices) {
        if (!proxy)
            continue;
        spa_hook_remove(&proxy->listener);
        if (proxy->proxy)
            pw_proxy_destroy(reinterpret_cast<pw_proxy *>(proxy->proxy));
        delete proxy;
    }
    const auto metadata = m_metadata;
    m_metadata.clear();
    for (MetadataProxy *proxy : metadata) {
        if (!proxy)
            continue;
        spa_hook_remove(&proxy->listener);
        if (proxy->proxy)
            pw_proxy_destroy(reinterpret_cast<pw_proxy *>(proxy->proxy));
        delete proxy;
    }
    if (m_registry) {
        spa_hook_remove(&m_registryListener);
        pw_proxy_destroy(reinterpret_cast<pw_proxy *>(m_registry));
        m_registry = nullptr;
    }
    if (m_core) {
        spa_hook_remove(&m_coreListener);
        pw_core_disconnect(m_core);
        m_core = nullptr;
    }
    if (m_context) {
        pw_context_destroy(m_context);
        m_context = nullptr;
    }
    pw_thread_loop_unlock(m_loop);
    pw_thread_loop_stop(m_loop);
    pw_thread_loop_destroy(m_loop);
    m_loop = nullptr;
    m_context = nullptr;
    m_core = nullptr;
    m_nodes.clear();
    m_defaults.clear();
    m_ports.clear();
    m_links.clear();
    m_devices.clear();
    if (m_connected) {
        m_connected = false;
        emit connectedChanged();
    }
}

int PipeWireGraph::activeSampleRate() const {
    const GraphNode preferred = m_nodes.value(findNodeByName(m_defaults.value(QStringLiteral("sink"))));
    if (preferred.sampleRate >= 8000)
        return preferred.sampleRate;
    const GraphNode *fallback = nullptr;
    for (const GraphNode &node : m_nodes) {
        if (!node.isSink || node.isStream || node.sampleRate < 8000)
            continue;
        if (!fallback || (fallback->isVirtual && !node.isVirtual)
            || (fallback->isVirtual == node.isVirtual && node.id < fallback->id))
            fallback = &node;
    }
    if (fallback)
        return fallback->sampleRate;
    return 48000;
}

QStringList PipeWireGraph::foreignProcessors() const {
    QStringList foreign;
    for (const GraphNode &node : m_nodes) {
        if (node.isForeignProcessor())
            foreign.append(node.name);
    }
    foreign.removeDuplicates();
    foreign.sort();
    return foreign;
}

QJsonObject PipeWireGraph::snapshotJson() const {
    QJsonArray nodes;
    for (const GraphNode &node : m_nodes)
        nodes.append(mixerNode(node.id).toJson());
    QJsonArray ports;
    for (const GraphPort &port : m_ports)
        ports.append(port.toJson());
    QJsonArray links;
    for (const GraphLink &link : m_links)
        links.append(link.toJson());
    QJsonArray devices;
    for (const GraphDevice &device : m_devices) {
        auto object = device.toJson();
        object.insert(QStringLiteral("selectableRoutes"), device.selectableRoutes(m_nodes));
        devices.append(object);
    }
    QJsonArray metadata;
    if (m_loop)
        pw_thread_loop_lock(m_loop);
    for (const MetadataProxy *proxy : m_metadata)
        metadata.append(QJsonObject{{QStringLiteral("id"), static_cast<qint64>(proxy->id)},
                                    {QStringLiteral("name"), proxy->name}});
    if (m_loop)
        pw_thread_loop_unlock(m_loop);
    const QStringList foreign = foreignProcessors();
    return {{QStringLiteral("connected"), m_connected}, {QStringLiteral("nodes"), nodes},
            {QStringLiteral("ports"), ports}, {QStringLiteral("links"), links},
            {QStringLiteral("devices"), devices},
            {QStringLiteral("metadata"), metadata},
            {QStringLiteral("defaultSink"), m_defaults.value(QStringLiteral("sink"))},
            {QStringLiteral("defaultSource"), m_defaults.value(QStringLiteral("source"))},
            {QStringLiteral("foreignProcessors"), QJsonArray::fromStringList(foreign)}};
}

GraphNode PipeWireGraph::mixerNode(uint32_t nodeId) const {
    const auto node = m_nodes.value(nodeId);
    return m_devices.value(node.deviceId.toUInt()).mixerNode(node);
}

bool PipeWireGraph::setNodeVolume(uint32_t nodeId, double volume) {
    return std::isfinite(volume) && setNodeChannelVolumes(nodeId, mixerNode(nodeId).levelsAtVolume(volume));
}

bool PipeWireGraph::setNodeChannelVolumes(uint32_t nodeId, const QVector<double> &volumes) {
    if (volumes.isEmpty() || volumes.size() > SPA_AUDIO_MAX_CHANNELS)
        return false;
    std::array<float, SPA_AUDIO_MAX_CHANNELS> values{};
    for (int i = 0; i < volumes.size(); ++i) {
        if (!std::isfinite(volumes[i]))
            return false;
        values[i] = static_cast<float>(std::clamp(volumes[i], 0.0, 1.5));
    }
    std::array<char, 2048> buffer{};
    spa_pod_builder builder = SPA_POD_BUILDER_INIT(buffer.data(), buffer.size());
    const auto *pod = reinterpret_cast<const spa_pod *>(spa_pod_builder_add_object(
        &builder, SPA_TYPE_OBJECT_Props, SPA_PARAM_Props, SPA_PROP_channelVolumes,
        SPA_POD_Array(sizeof(float), SPA_TYPE_Float, uint32_t(volumes.size()), values.data())));
    return writeMixerProps(nodeId, pod);
}

bool PipeWireGraph::setNodeMute(uint32_t nodeId, bool muted) {
    std::array<char, 256> buffer{};
    spa_pod_builder builder = SPA_POD_BUILDER_INIT(buffer.data(), buffer.size());
    const auto *pod = reinterpret_cast<const spa_pod *>(spa_pod_builder_add_object(
        &builder, SPA_TYPE_OBJECT_Props, SPA_PARAM_Props, SPA_PROP_mute, SPA_POD_Bool(muted)));
    return writeMixerProps(nodeId, pod);
}

bool PipeWireGraph::writeMixerProps(uint32_t nodeId, const spa_pod *props) {
    if (!m_loop || !props)
        return false;
    const auto node = m_nodes.value(nodeId);
    const auto card = node.deviceId.toUInt();
    const auto route = m_devices.value(card).mixerRoute(node);
    if (!route.isEmpty())
        return writeRoute(card, route.value("index").toInt(), node.profileDevice(),
                          node.isSink ? SPA_DIRECTION_OUTPUT : SPA_DIRECTION_INPUT, true, props);

    pw_thread_loop_lock(m_loop);
    const auto *proxy = m_proxies.value(nodeId);
    const bool ok = proxy && proxy->proxy && pw_node_set_param(proxy->proxy, SPA_PARAM_Props, 0, props) >= 0;
    pw_thread_loop_unlock(m_loop);
    return ok;
}

void PipeWireGraph::setNodeParamValues(uint32_t nodeId,
                                        const QVector<QPair<QString, double>> &values) {
    if (!m_loop || values.isEmpty())
        return;
    pw_thread_loop_lock(m_loop);
    auto it = m_proxies.constFind(nodeId);
    if (it != m_proxies.constEnd() && *it && (*it)->proxy) {
        std::array<char, 4096> buffer{};
        spa_pod_builder builder = SPA_POD_BUILDER_INIT(buffer.data(), buffer.size());
        spa_pod_frame frames[2];
        spa_pod_builder_push_object(&builder, &frames[0], SPA_TYPE_OBJECT_Props, SPA_PARAM_Props);
        spa_pod_builder_prop(&builder, SPA_PROP_params, 0);
        spa_pod_builder_push_struct(&builder, &frames[1]);
        for (const auto &entry : values) {
            const QByteArray name = entry.first.toUtf8();
            spa_pod_builder_string(&builder, name.constData());
            spa_pod_builder_float(&builder, static_cast<float>(entry.second));
        }
        spa_pod_builder_pop(&builder, &frames[1]);
        const spa_pod *pod = static_cast<const spa_pod *>(spa_pod_builder_pop(&builder, &frames[0]));
        pw_node_set_param((*it)->proxy, SPA_PARAM_Props, 0, pod);
    }
    pw_thread_loop_unlock(m_loop);
}

uint32_t PipeWireGraph::findNodeByName(const QString &name) const {
    for (const GraphNode &node : m_nodes)
        if (node.name == name)
            return node.id;
    return 0;
}

uint32_t PipeWireGraph::findPort(uint32_t nodeId, const QString &name) const {
    for (const GraphPort &port : m_ports)
        if (port.nodeId == nodeId && port.name == name)
            return port.id;
    return 0;
}

QVector<uint32_t> PipeWireGraph::nodePorts(uint32_t nodeId, const QString &direction) const {
    QVector<uint32_t> result;
    for (const GraphPort &port : m_ports)
        if (port.nodeId == nodeId && (direction.isEmpty() || port.direction == direction))
            result.append(port.id);
    std::sort(result.begin(), result.end());
    return result;
}

bool PipeWireGraph::setDefaultNode(uint32_t nodeId, bool playback) {
    const GraphNode node = m_nodes.value(nodeId);
    if (!m_loop || node.name.isEmpty() || node.isStream || !(playback ? node.isSink : node.isSource))
        return false;
    const QByteArray value = QJsonDocument(QJsonObject{{QStringLiteral("name"), node.name}})
                                 .toJson(QJsonDocument::Compact);
    const char *key = playback ? "default.configured.audio.sink" : "default.configured.audio.source";
    bool sent = false;
    pw_thread_loop_lock(m_loop);
    if (MetadataProxy *metadata = metadataNamed(QStringLiteral("default")))
        sent = pw_metadata_set_property(metadata->proxy, 0, key, "Spa:String:JSON", value.constData()) >= 0;
    pw_thread_loop_unlock(m_loop);
    return sent;
}

bool PipeWireGraph::moveStream(uint32_t streamNodeId, uint32_t targetNodeId) {
    const auto stream = m_nodes.value(streamNodeId);
    if (!m_loop || !stream.isStream || stream.isPeacepipe())
        return false;
    const auto target = m_nodes.value(targetNodeId);
    if (targetNodeId && (target.serial.isEmpty() || target.isStream
        || !((stream.isPlayback && target.isSink) || (stream.isCapture && target.isSource))))
        return false;

    // A zero target means "follow the session default" again. Only explicit
    // user choices write this metadata, which WirePlumber remembers by role.
    const auto serial = target.serial.toUtf8();
    bool sent = false;
    pw_thread_loop_lock(m_loop);
    if (MetadataProxy *metadata = metadataNamed(QStringLiteral("default")))
        sent = pw_metadata_set_property(metadata->proxy, stream.id, "target.object",
                                        targetNodeId ? "Spa:Id" : nullptr,
                                        targetNodeId ? serial.constData() : nullptr) >= 0;
    pw_thread_loop_unlock(m_loop);
    return sent;
}

bool PipeWireGraph::setDeviceProfile(uint32_t deviceId, int index, bool save, QString *error) {
    if (!m_loop)
        return false;
    bool ok = false;
    pw_thread_loop_lock(m_loop);
    auto it = m_deviceProxies.constFind(deviceId);
    if (it != m_deviceProxies.constEnd() && *it && (*it)->proxy) {
        std::array<char, 1024> buffer{};
        spa_pod_builder builder = SPA_POD_BUILDER_INIT(buffer.data(), buffer.size());
        const spa_pod *pod = reinterpret_cast<const spa_pod *>(spa_pod_builder_add_object(
            &builder, SPA_TYPE_OBJECT_ParamProfile, SPA_PARAM_Profile,
            SPA_PARAM_PROFILE_index, SPA_POD_Int(index),
            SPA_PARAM_PROFILE_save, SPA_POD_Bool(save)));
        ok = pw_device_set_param((*it)->proxy, SPA_PARAM_Profile, 0, pod) >= 0;
    }
    pw_thread_loop_unlock(m_loop);
    if (!ok && error)
        *error = QStringLiteral("device does not support profile %1").arg(index);
    return ok;
}

bool PipeWireGraph::setClockSettings(int sampleRate, int quantum, int minQuantum,
                                     int maxQuantum, QString *error) {
    if (!m_loop) {
        if (error)
            *error = QStringLiteral("Wait for PipeWire to reconnect before changing the clock.");
        return false;
    }
    struct Setting { const char *key; int value; };
    const Setting settings[] = {
        {"clock.rate", sampleRate},
        {"clock.quantum", quantum},
        {"clock.min-quantum", minQuantum},
        {"clock.max-quantum", maxQuantum},
    };
    pw_thread_loop_lock(m_loop);
    MetadataProxy *metadata = metadataNamed(QStringLiteral("settings"));
    if (!metadata) {
        pw_thread_loop_unlock(m_loop);
        if (error)
            *error = QStringLiteral("PipeWire did not publish its clock settings. Check the metadata module.");
        return false;
    }
    bool sent = true;
    for (const Setting &setting : settings) {
        if (setting.value <= 0)
            continue;
        const QByteArray value = QByteArray::number(setting.value);
        if (pw_metadata_set_property(metadata->proxy, 0, setting.key, "Spa:Int", value.constData()) < 0)
            sent = false;
    }
    pw_thread_loop_unlock(m_loop);
    if (!sent && error)
        *error = QStringLiteral("PipeWire rejected a clock setting.");
    return sent;
}

bool PipeWireGraph::setNodeLatencyNs(uint32_t nodeId, int latencyNs, QString *error) {
    if (!m_loop || latencyNs < 0)
        return false;
    bool ok = false;
    pw_thread_loop_lock(m_loop);
    auto it = m_proxies.constFind(nodeId);
    if (it != m_proxies.constEnd() && *it && (*it)->proxy) {
        uint8_t buffer[256];
        spa_pod_builder builder = SPA_POD_BUILDER_INIT(buffer, sizeof(buffer));
        spa_process_latency_info info = SPA_PROCESS_LATENCY_INFO_INIT(
            .ns = static_cast<int64_t>(latencyNs));
        const spa_pod *pod = spa_process_latency_build(&builder, SPA_PARAM_ProcessLatency, &info);
        ok = pw_node_set_param((*it)->proxy, SPA_PARAM_ProcessLatency, 0, pod) >= 0;
    }
    pw_thread_loop_unlock(m_loop);
    if (!ok && error)
        *error = QStringLiteral("node does not accept latency changes");
    return ok;
}

bool PipeWireGraph::setDeviceRoute(uint32_t deviceId, int index, const QString &direction,
                                   bool save, QString *error, uint32_t nodeId) {
    int endpoint = -1;
    const auto choices = m_devices.value(deviceId).selectableRoutes(m_nodes);
    for (const auto &choice : choices) {
        const auto route = choice.toObject();
        if (route.value("index").toInt() != index || route.value("direction") != direction
            || (nodeId && route.value("node").toInt() != int(nodeId)))
            continue;
        if (endpoint >= 0) {
            if (error)
                *error = QStringLiteral("Select a specific output or input for this route");
            return false;
        }
        endpoint = route.value("device").toInt(-1);
    }
    if (!m_loop || endpoint < 0) {
        if (error)
            *error = QStringLiteral("Check the jack connection and active sound card profile");
        return false;
    }
    const auto dir = direction == "input" ? SPA_DIRECTION_INPUT : SPA_DIRECTION_OUTPUT;
    const bool ok = writeRoute(deviceId, index, endpoint, dir, save);
    if (!ok && error)
        *error = QStringLiteral("device does not support route %1").arg(index);
    return ok;
}

bool PipeWireGraph::writeRoute(uint32_t deviceId, int index, int endpoint, spa_direction direction,
                               bool save, const spa_pod *props) {
    std::array<char, 4096> buffer{};
    spa_pod_builder builder = SPA_POD_BUILDER_INIT(buffer.data(), buffer.size());
    spa_pod_frame frame{};
    spa_pod_builder_push_object(&builder, &frame, SPA_TYPE_OBJECT_ParamRoute, SPA_PARAM_Route);
    spa_pod_builder_add(&builder, SPA_PARAM_ROUTE_index, SPA_POD_Int(index),
                        SPA_PARAM_ROUTE_device, SPA_POD_Int(endpoint),
                        SPA_PARAM_ROUTE_direction, SPA_POD_Id(direction),
                        SPA_PARAM_ROUTE_save, SPA_POD_Bool(save), 0);
    if (props)
        spa_pod_builder_add(&builder, SPA_PARAM_ROUTE_props, SPA_POD_Pod(props), 0);
    const auto *pod = static_cast<const spa_pod *>(spa_pod_builder_pop(&builder, &frame));

    pw_thread_loop_lock(m_loop);
    const auto *proxy = m_deviceProxies.value(deviceId);
    // A concurrent jack switch must not let a late volume write restore
    // the previous port.
    const bool ok = proxy && proxy->proxy && pod
        && (!props || proxy->info.activeRoutes.value(endpoint).value("index").toInt(-1) == index)
        && pw_device_set_param(proxy->proxy, SPA_PARAM_Route, 0, pod) >= 0;
    pw_thread_loop_unlock(m_loop);
    return ok;
}

uint32_t PipeWireGraph::createLink(uint32_t outputNode, uint32_t inputNode,
                                   const QString &outputPort, const QString &inputPort,
                                   bool peacepipeOwned, QString *error, bool passive, bool automatic) {
    if (!m_core || !m_loop)
        return 0;
    const uint32_t outputPortId = outputPort.isEmpty()
                                      ? nodePorts(outputNode, QStringLiteral("out")).value(0)
                                      : findPort(outputNode, outputPort);
    const uint32_t inputPortId = inputPort.isEmpty()
                                     ? nodePorts(inputNode, QStringLiteral("in")).value(0)
                                     : findPort(inputNode, inputPort);
    if (outputPortId == 0 || inputPortId == 0) {
        if (error)
            *error = QStringLiteral("could not find ports for %1 -> %2").arg(outputNode).arg(inputNode);
        return 0;
    }
    pw_properties *props = pw_properties_new(
        PW_KEY_LINK_OUTPUT_NODE, QByteArray::number(outputNode).constData(),
        PW_KEY_LINK_OUTPUT_PORT, QByteArray::number(outputPortId).constData(),
        PW_KEY_LINK_INPUT_NODE, QByteArray::number(inputNode).constData(),
        PW_KEY_LINK_INPUT_PORT, QByteArray::number(inputPortId).constData(),
        PW_KEY_OBJECT_LINGER, "false",
        nullptr);
    if (peacepipeOwned)
        pw_properties_set(props, "peacepipe.owner", "true");
    if (automatic)
        pw_properties_set(props, "peacepipe.automatic", "true");
    if (passive)
        pw_properties_set(props, PW_KEY_LINK_PASSIVE, "true");
    pw_thread_loop_lock(m_loop);
    auto *proxy = static_cast<pw_proxy *>(pw_core_create_object(
        m_core, "link-factory", PW_TYPE_INTERFACE_Link,
        PW_VERSION_LINK, &props->dict, 0));
    if (!proxy) {
        pw_thread_loop_unlock(m_loop);
        pw_properties_free(props);
        if (error)
            *error = QStringLiteral("link-factory rejected %1 -> %2").arg(outputNode).arg(inputNode);
        return 0;
    }
    auto *factoryLink = new FactoryLinkProxy;
    factoryLink->graph = this;
    factoryLink->proxy = proxy;
    static const pw_proxy_events events = [] {
        pw_proxy_events e{};
        e.version = PW_VERSION_PROXY_EVENTS;
        e.destroy = &onLinkFactoryDestroyed;
        e.bound = &onLinkFactoryBound;
        e.removed = &onLinkFactoryRemoved;
        return e;
    }();
    pw_proxy_add_listener(proxy, &factoryLink->listener, &events, factoryLink);
    const uint32_t localId = pw_proxy_get_id(proxy);
    const uint32_t boundId = pw_proxy_get_bound_id(proxy);
    m_linkFactoryProxies.insert(proxy, boundId);
    pw_thread_loop_unlock(m_loop);
    pw_properties_free(props);
    return boundId != SPA_ID_INVALID ? boundId : localId;
}

bool PipeWireGraph::destroyLink(uint32_t linkId, bool peacepipeOnly, QString *error) {
    if (!m_loop)
        return false;
    auto it = m_links.constFind(linkId);
    if (it == m_links.constEnd() || (peacepipeOnly && !it->peacepipeOwned)) {
        if (error)
            *error = peacepipeOnly ? QStringLiteral("refusing to destroy a foreign link")
                                   : QStringLiteral("unknown link");
        return false;
    }
    pw_thread_loop_lock(m_loop);
    auto *rawProxy = m_linkFactoryProxies.key(linkId, nullptr);
    if (!rawProxy) {
        pw_thread_loop_unlock(m_loop);
        if (error)
            *error = QStringLiteral("Peacepipe no longer owns link %1").arg(linkId);
        return false;
    }
    m_linkFactoryProxies.remove(rawProxy);
    if (m_core)
        pw_core_destroy(m_core, rawProxy);
    pw_thread_loop_unlock(m_loop);
    return true;
}

int PipeWireGraph::destroyPeacepipeLinks(uint32_t nodeId) {
    int count = 0;
    const auto links = m_links;
    for (const GraphLink &link : links) {
        if (!link.peacepipeOwned)
            continue;
        if (nodeId != 0 && link.outputNode != nodeId && link.inputNode != nodeId)
            continue;
        if (destroyLink(link.id, true))
            ++count;
    }
    return count;
}

void PipeWireGraph::virtualProxyBound(uint32_t id, pw_proxy *proxy) {
    auto entry = m_virtualNodes.find(proxy);
    if (!m_stopping && entry != m_virtualNodes.end())
        entry.value() = id;
}

void PipeWireGraph::virtualProxyRemoved(pw_proxy *proxy) {
    if (!m_stopping)
        m_virtualNodes.remove(proxy);
}

void PipeWireGraph::linkProxyBound(uint32_t id, pw_proxy *proxy) {
    auto entry = m_linkFactoryProxies.find(proxy);
    if (!m_stopping && entry != m_linkFactoryProxies.end())
        entry.value() = id;
}

void PipeWireGraph::linkProxyRemoved(pw_proxy *proxy) {
    if (!m_stopping)
        m_linkFactoryProxies.remove(proxy);
}

uint32_t PipeWireGraph::createVirtualSink(const QString &name, const QString &description,
                                          int channels, QString *error) {
    return createVirtualDevice(name, description, channels, false, error);
}

uint32_t PipeWireGraph::createVirtualSource(const QString &name, const QString &description,
                                            int channels, QString *error) {
    return createVirtualDevice(name, description, channels, true, error);
}

uint32_t PipeWireGraph::createVirtualDevice(const QString &name, const QString &description,
                                           int channels, bool source, QString *error) {
    if (!m_core || !m_loop || channels < 1 || channels > 8) {
        if (error)
            *error = QStringLiteral("cannot create virtual device %1 with %2 channels")
                         .arg(name).arg(channels);
        return 0;
    }
    const QByteArray positions = channelLayout(channels).join(',');
    pw_properties *properties = pw_properties_new(
        PW_KEY_FACTORY_NAME, "support.null-audio-sink",
        PW_KEY_NODE_NAME, name.toUtf8().constData(),
        PW_KEY_NODE_DESCRIPTION, description.toUtf8().constData(),
        PW_KEY_MEDIA_CLASS, source ? "Audio/Source/Virtual" : "Audio/Sink",
        SPA_KEY_AUDIO_POSITION, positions.constData(),
        PW_KEY_NODE_VIRTUAL, "true",
        PW_KEY_OBJECT_LINGER, "false",
        "peacepipe.owner", "true",
        nullptr);
    if (!source)
        pw_properties_set(properties, "monitor.channel-volumes", "true");
    pw_thread_loop_lock(m_loop);
    auto *proxy = static_cast<pw_proxy *>(pw_core_create_object(
        m_core, "adapter", PW_TYPE_INTERFACE_Node, PW_VERSION_NODE,
        &properties->dict, 0));
    if (!proxy) {
        pw_thread_loop_unlock(m_loop);
        pw_properties_free(properties);
        if (error)
            *error = QStringLiteral("could not create virtual device %1").arg(name);
        return 0;
    }
    auto *virtualProxy = new VirtualProxy;
    virtualProxy->graph = this;
    virtualProxy->proxy = proxy;
    virtualProxy->source = source;
    static const pw_proxy_events events = [] {
        pw_proxy_events e{};
        e.version = PW_VERSION_PROXY_EVENTS;
        e.destroy = &onVirtualDestroyed;
        e.bound = &onVirtualBound;
        e.removed = &onVirtualRemoved;
        return e;
    }();
    pw_proxy_add_listener(proxy, &virtualProxy->listener, &events, virtualProxy);
    const auto boundId = pw_proxy_get_bound_id(proxy);
    // Client-local proxy IDs and registry IDs are different namespaces.
    m_virtualNodes.insert(proxy, boundId);
    pw_thread_loop_unlock(m_loop);
    pw_properties_free(properties);
    return boundId == SPA_ID_INVALID ? 0 : boundId;
}

bool PipeWireGraph::destroyVirtualNode(uint32_t nodeId, QString *error) {
    auto *proxy = m_virtualNodes.key(nodeId, nullptr);
    if (!proxy || !m_loop || !m_core || !nodeId || nodeId == SPA_ID_INVALID) {
        if (error)
            *error = QStringLiteral("Peacepipe does not own virtual node %1").arg(nodeId);
        return false;
    }
    destroyPeacepipeLinks(nodeId);
    pw_thread_loop_lock(m_loop);
    m_virtualNodes.remove(proxy);
    pw_core_destroy(m_core, proxy);
    pw_thread_loop_unlock(m_loop);
    return true;
}

PipeWireGraph::MetadataProxy *PipeWireGraph::metadataNamed(const QString &name) const {
    // A manually created "default" metadata object can coexist with
    // WirePlumber's. Write to the one publishing the live audio defaults.
    MetadataProxy *result = nullptr;
    for (MetadataProxy *metadata : m_metadata) {
        if (!metadata || metadata->name != name)
            continue;
        if (metadata->publishesDefaults)
            return metadata;
        if (!result || metadata->id < result->id)
            result = metadata;
    }
    return result;
}

int PipeWireGraph::onMetadataProperty(void *data, uint32_t subject, const char *key,
                                      const char *type, const char *value) {
    auto *metadata = static_cast<MetadataProxy *>(data);
    if (!metadata || !metadata->graph || !key || subject != 0 || metadata->name != "default")
        return 0;
    // default.configured.audio.* is a request. Only report what the
    // session manager actually selected, including hardware fallback.
    QString role;
    if (std::strcmp(key, "default.audio.sink") == 0)
        role = QStringLiteral("sink");
    else if (std::strcmp(key, "default.audio.source") == 0)
        role = QStringLiteral("source");
    else
        return 0;
    metadata->publishesDefaults = true;
    QString name;
    if (value && type && std::strcmp(type, "Spa:String:JSON") == 0) {
        const QJsonObject object = QJsonDocument::fromJson(QByteArray(value)).object();
        name = object.value(QStringLiteral("name")).toString();
    } else if (value) {
        name = QString::fromUtf8(value);
    }
    PipeWireGraph *graph = metadata->graph;
    const uint64_t epoch = graph->m_epoch.load(std::memory_order_acquire);
    QMetaObject::invokeMethod(graph, [graph, role, name, epoch] {
        if (graph->m_stopping || epoch != graph->m_epoch.load(std::memory_order_acquire))
            return;
        if (graph->m_defaults.value(role) == name)
            return;
        graph->m_defaults.insert(role, name);
        emit graph->graphStructureChanged();
        emit graph->graphChanged();
    }, Qt::QueuedConnection);
    return 0;
}

void PipeWireGraph::addPortProxy(uint32_t id, const spa_dict *props) {
    PortProxy *proxy = new PortProxy;
    proxy->graph = this;
    proxy->id = id;
    proxy->proxy = static_cast<pw_port *>(
        pw_registry_bind(m_registry, id, PW_TYPE_INTERFACE_Port, PW_VERSION_PORT, 0));
    if (!proxy->proxy) {
        delete proxy;
        return;
    }
    static const pw_port_events portEvents = {
        .version = PW_VERSION_PORT_EVENTS,
        .info = &PipeWireGraph::onPortInfo,
        .param = nullptr,
    };
    pw_port_add_listener(proxy->proxy, &proxy->listener, &portEvents, proxy);
    m_portProxies.insert(id, proxy);
    GraphPort port;
    port.id = id;
    port.nodeId = dictValue(props, PW_KEY_NODE_ID).toUInt();
    port.name = dictValue(props, PW_KEY_PORT_NAME);
    port.channel = dictValue(props, PW_KEY_AUDIO_CHANNEL);
    port.format = dictValue(props, PW_KEY_FORMAT_DSP);
    port.direction = dictValue(props, PW_KEY_PORT_DIRECTION);
    port.properties = dictToJson(props);
    proxy->info = port;
    publishPort(port);
}

void PipeWireGraph::onPortInfo(void *data, const pw_port_info *info) {
    auto *proxy = static_cast<PortProxy *>(data);
    if (!proxy || !proxy->graph || !info)
        return;
    GraphPort port = proxy->info;
    port.id = proxy->id;
    port.direction = info->direction == SPA_DIRECTION_INPUT ? QStringLiteral("in")
                                                            : QStringLiteral("out");
    if (info->change_mask & PW_PORT_CHANGE_MASK_PROPS)
        port.properties = dictToJson(info->props);
    const QString node = dictValue(info->props, PW_KEY_NODE_ID);
    if (!node.isEmpty())
        port.nodeId = node.toUInt();
    const QString name = dictValue(info->props, PW_KEY_PORT_NAME);
    if (!name.isEmpty())
        port.name = name;
    const QString channel = dictValue(info->props, PW_KEY_AUDIO_CHANNEL);
    if (!channel.isEmpty())
        port.channel = channel;
    proxy->info = port;
    proxy->graph->publishPort(port);
}

void PipeWireGraph::addLinkProxy(uint32_t id, const spa_dict *props) {
    LinkProxy *proxy = new LinkProxy;
    proxy->graph = this;
    proxy->id = id;
    proxy->proxy = static_cast<pw_link *>(
        pw_registry_bind(m_registry, id, PW_TYPE_INTERFACE_Link, PW_VERSION_LINK, 0));
    if (!proxy->proxy) {
        delete proxy;
        return;
    }
    static const pw_link_events linkEvents = {
        .version = PW_VERSION_LINK_EVENTS,
        .info = &PipeWireGraph::onLinkInfo,
    };
    pw_link_add_listener(proxy->proxy, &proxy->listener, &linkEvents, proxy);
    m_linkProxies.insert(id, proxy);
    GraphLink link;
    link.id = id;
    link.outputNode = dictValue(props, PW_KEY_LINK_OUTPUT_NODE).toUInt();
    link.inputNode = dictValue(props, PW_KEY_LINK_INPUT_NODE).toUInt();
    link.outputPort = dictValue(props, PW_KEY_LINK_OUTPUT_PORT).toUInt();
    link.inputPort = dictValue(props, PW_KEY_LINK_INPUT_PORT).toUInt();
    link.peacepipeOwned = dictValue(props, "peacepipe.owner") == QStringLiteral("true");
    link.passive = dictValue(props, PW_KEY_LINK_PASSIVE) == QStringLiteral("true");
    link.properties = dictToJson(props);
    proxy->info = link;
    publishLink(link);
}

void PipeWireGraph::onLinkInfo(void *data, const pw_link_info *info) {
    auto *proxy = static_cast<LinkProxy *>(data);
    if (!proxy || !proxy->graph || !info)
        return;
    GraphLink link = proxy->info;
    link.id = proxy->id;
    link.outputNode = info->output_node_id;
    link.inputNode = info->input_node_id;
    link.outputPort = info->output_port_id;
    link.inputPort = info->input_port_id;
    link.state = linkStateName(info->state);
    if (info->change_mask & PW_LINK_CHANGE_MASK_PROPS)
        link.properties = dictToJson(info->props);
    link.peacepipeOwned = link.properties.value(QStringLiteral("peacepipe.owner")).toString()
                              == QStringLiteral("true")
                          || link.peacepipeOwned;
    link.passive = link.properties.value(QStringLiteral("link.passive")).toString()
                       == QStringLiteral("true")
                   || link.passive;
    proxy->info = link;
    proxy->graph->publishLink(link);
}

void PipeWireGraph::addDeviceProxy(uint32_t id, const spa_dict *props) {
    DeviceProxy *proxy = new DeviceProxy;
    proxy->graph = this;
    proxy->id = id;
    proxy->proxy = static_cast<pw_device *>(
        pw_registry_bind(m_registry, id, PW_TYPE_INTERFACE_Device, PW_VERSION_DEVICE, 0));
    if (!proxy->proxy) {
        delete proxy;
        return;
    }
    static const pw_device_events deviceEvents = {
        .version = PW_VERSION_DEVICE_EVENTS,
        .info = &PipeWireGraph::onDeviceInfo,
        .param = &PipeWireGraph::onDeviceParam,
    };
    pw_device_add_listener(proxy->proxy, &proxy->listener, &deviceEvents, proxy);
    m_deviceProxies.insert(id, proxy);
    GraphDevice device;
    device.id = id;
    device.name = dictValue(props, PW_KEY_DEVICE_NAME);
    if (device.name.isEmpty())
        device.name = dictValue(props, PW_KEY_NODE_NAME);
    device.description = dictValue(props, PW_KEY_DEVICE_DESCRIPTION);
    device.api = dictValue(props, PW_KEY_DEVICE_API);
    device.bus = dictValue(props, "device.bus");
    device.formFactor = dictValue(props, "device.form-factor");
    device.isBluetooth = device.api.contains(QStringLiteral("bluez"), Qt::CaseInsensitive)
                         || device.bus.compare(QStringLiteral("bluetooth"), Qt::CaseInsensitive) == 0;
    device.properties = dictToJson(props);
    proxy->info = device;
    publishDevice(device);
}

void PipeWireGraph::onDeviceInfo(void *data, const pw_device_info *info) {
    auto *proxy = static_cast<DeviceProxy *>(data);
    if (!proxy || !proxy->graph || !info)
        return;
    GraphDevice device = proxy->info;
    if (info->change_mask & PW_DEVICE_CHANGE_MASK_PARAMS) {
        // Device changes (including plug detection) arrive as param serials.
        // Client devices can enumerate asynchronously and never deliver the
        // new value via subscribe_params alone. Read the changed lists once.
        for (uint32_t i = 0; i < info->n_params; ++i) {
            const auto &param = info->params[i];
            if (param.id != SPA_PARAM_EnumProfile && param.id != SPA_PARAM_Profile
                && param.id != SPA_PARAM_EnumRoute && param.id != SPA_PARAM_Route)
                continue;
            const auto flags = uint32_t(param.flags);
            if (proxy->paramFlags.value(param.id, SPA_ID_INVALID) == flags)
                continue;
            proxy->paramFlags.insert(param.id, flags);
            if (flags & SPA_PARAM_INFO_READ)
                pw_device_enum_params(proxy->proxy, 0, param.id, 0, UINT32_MAX, nullptr);
        }
    }
    if (info->change_mask & PW_DEVICE_CHANGE_MASK_PROPS) {
        device.properties = dictToJson(info->props);
        device.properties.insert(QStringLiteral("currentProfile"), proxy->currentProfile);
        device.properties.insert(QStringLiteral("currentRoute"), proxy->currentRoute);
    }
    const auto name = dictValue(info->props, PW_KEY_DEVICE_NAME);
    if (!name.isEmpty())
        device.name = name;
    const QString description = dictValue(info->props, PW_KEY_DEVICE_DESCRIPTION);
    if (!description.isEmpty())
        device.description = description;
    const QString api = dictValue(info->props, PW_KEY_DEVICE_API);
    if (!api.isEmpty())
        device.api = api;
    device.isBluetooth = device.api.contains(QStringLiteral("bluez"), Qt::CaseInsensitive)
                         || device.bus.compare(QStringLiteral("bluetooth"), Qt::CaseInsensitive) == 0;
    proxy->info = device;
    proxy->graph->publishDevice(device);
}

void PipeWireGraph::onDeviceParam(void *data, int, uint32_t id, uint32_t index, uint32_t,
                                  const spa_pod *param) {
    auto *proxy = static_cast<DeviceProxy *>(data);
    if (!proxy || !proxy->graph || !param || SPA_POD_TYPE(param) != SPA_TYPE_Object)
        return;
    QJsonObject value = podValue(param).toObject();
    value.insert(QStringLiteral("kind"), id == SPA_PARAM_EnumProfile || id == SPA_PARAM_Profile
                                                ? QStringLiteral("profile")
                                                : id == SPA_PARAM_EnumRoute || id == SPA_PARAM_Route
                                                      ? QStringLiteral("route")
                                                      : QStringLiteral("props"));
    GraphDevice device = proxy->info;
    if (id == SPA_PARAM_EnumProfile || id == SPA_PARAM_EnumRoute) {
        auto &rows = id == SPA_PARAM_EnumProfile ? device.profiles : device.routes;
        if (index == 0)
            rows = {};
        rows.append(value);
    } else if (id == SPA_PARAM_Profile) {
        if (proxy->currentProfile.value("index") != value.value("index"))
            device.activeRoutes.clear();
        proxy->currentProfile = value;
        device.properties.insert(QStringLiteral("currentProfile"), value);
    } else if (id == SPA_PARAM_Route) {
        const int endpoint = value.value("device").toInt(-1);
        if (endpoint >= 0)
            device.activeRoutes.insert(endpoint, value);
        proxy->currentRoute = value;
        device.properties.insert(QStringLiteral("currentRoute"), value);
    }
    proxy->info = device;
    proxy->graph->publishDevice(device);
}

void PipeWireGraph::removeMetadata(uint32_t id) {
    auto it = m_metadata.find(id);
    if (it == m_metadata.end())
        return;
    MetadataProxy *metadata = it.value();
    m_metadata.erase(it);
    if (metadata) {
        spa_hook_remove(&metadata->listener);
        if (metadata->proxy)
            pw_proxy_destroy(reinterpret_cast<pw_proxy *>(metadata->proxy));
        delete metadata;
    }
}

void PipeWireGraph::onRegistryGlobal(void *data, uint32_t id, uint32_t,
                                     const char *type, uint32_t, const spa_dict *props) {
    auto *graph = static_cast<PipeWireGraph *>(data);
    if (!graph || graph->m_stopping || !type)
        return;
    if (std::strcmp(type, PW_TYPE_INTERFACE_Metadata) == 0) {
        MetadataProxy *metadata = new MetadataProxy;
        metadata->graph = graph;
        metadata->id = id;
        metadata->name = dictValue(props, "metadata.name");
        metadata->proxy = static_cast<pw_metadata *>(
            pw_registry_bind(graph->m_registry, id, type, PW_VERSION_METADATA, 0));
        if (!metadata->proxy) {
            delete metadata;
            return;
        }
        static const pw_metadata_events metadataEvents = {
            .version = PW_VERSION_METADATA_EVENTS,
            .property = &PipeWireGraph::onMetadataProperty,
        };
        pw_metadata_add_listener(metadata->proxy, &metadata->listener, &metadataEvents, metadata);
        graph->m_metadata.insert(id, metadata);
        return;
    }
    if (std::strcmp(type, PW_TYPE_INTERFACE_Port) == 0) {
        graph->addPortProxy(id, props);
        return;
    }
    if (std::strcmp(type, PW_TYPE_INTERFACE_Link) == 0) {
        graph->addLinkProxy(id, props);
        return;
    }
    if (std::strcmp(type, PW_TYPE_INTERFACE_Device) == 0) {
        graph->addDeviceProxy(id, props);
        return;
    }
    if (std::strcmp(type, PW_TYPE_INTERFACE_Node) != 0)
        return;

    GraphNode node;
    node.id = id;
    node.serial = dictValue(props, PW_KEY_OBJECT_SERIAL);
    node.name = dictValue(props, PW_KEY_NODE_NAME);
    node.description = dictValue(props, PW_KEY_NODE_DESCRIPTION);
    node.mediaClass = dictValue(props, PW_KEY_MEDIA_CLASS);
    node.applicationName = dictValue(props, PW_KEY_APP_NAME);
    node.deviceName = dictValue(props, PW_KEY_DEVICE_NAME);
    node.deviceId = dictValue(props, PW_KEY_DEVICE_ID);
    node.deviceSerial = dictValue(props, "device.serial");
    node.isStream = node.mediaClass.startsWith(QStringLiteral("Stream/"), Qt::CaseInsensitive);
    node.isPlayback = node.mediaClass.startsWith(QStringLiteral("Stream/Output/"), Qt::CaseInsensitive);
    node.isCapture = node.mediaClass.startsWith(QStringLiteral("Stream/Input/"), Qt::CaseInsensitive);
    node.isSink = node.mediaClass.contains(QStringLiteral("Sink"), Qt::CaseInsensitive)
                  || node.isPlayback;
    node.isSource = node.mediaClass.contains(QStringLiteral("Source"), Qt::CaseInsensitive)
                    || node.isCapture;
    node.isVirtual = dictValue(props, PW_KEY_NODE_VIRTUAL) == QStringLiteral("true")
                     || dictValue(props, "peacepipe.owner") == QStringLiteral("true");
    node.properties = dictToJson(props);
    if (!isAudioNode(node))
        return;

    NodeProxy *proxy = new NodeProxy;
    proxy->graph = graph;
    proxy->id = id;
    proxy->nodeInfo = node;
    proxy->proxy = static_cast<pw_node *>(
        pw_registry_bind(graph->m_registry, id, type, PW_VERSION_NODE, 0));
    if (!proxy->proxy) {
        delete proxy;
        return;
    }
    static const pw_node_events nodeEvents = {
        .version = PW_VERSION_NODE_EVENTS,
        .info = &PipeWireGraph::onNodeInfo,
        .param = &PipeWireGraph::onNodeParam,
    };
    pw_node_add_listener(proxy->proxy, &proxy->listener, &nodeEvents, proxy);
    graph->m_proxies.insert(id, proxy);
    graph->publishNode(node);

    uint32_t ids[] = {SPA_PARAM_Props, SPA_PARAM_Format};
    pw_node_subscribe_params(proxy->proxy, ids, 2);
}

void PipeWireGraph::onRegistryGlobalRemove(void *data, uint32_t id) {
    auto *graph = static_cast<PipeWireGraph *>(data);
    if (!graph)
        return;
    auto it = graph->m_proxies.find(id);
    if (it != graph->m_proxies.end()) {
        NodeProxy *proxy = it.value();
        graph->m_proxies.erase(it);
        if (proxy) {
            spa_hook_remove(&proxy->listener);
            if (proxy->proxy)
                pw_proxy_destroy(reinterpret_cast<pw_proxy *>(proxy->proxy));
            delete proxy;
        }
    }
    auto port = graph->m_portProxies.find(id);
    if (port != graph->m_portProxies.end()) {
        PortProxy *proxy = port.value();
        graph->m_portProxies.erase(port);
        if (proxy) {
            spa_hook_remove(&proxy->listener);
            if (proxy->proxy)
                pw_proxy_destroy(reinterpret_cast<pw_proxy *>(proxy->proxy));
            delete proxy;
        }
    }
    auto link = graph->m_linkProxies.find(id);
    if (link != graph->m_linkProxies.end()) {
        LinkProxy *proxy = link.value();
        graph->m_linkProxies.erase(link);
        if (proxy) {
            spa_hook_remove(&proxy->listener);
            if (proxy->proxy)
                pw_proxy_destroy(reinterpret_cast<pw_proxy *>(proxy->proxy));
            delete proxy;
        }
    }
    auto device = graph->m_deviceProxies.find(id);
    if (device != graph->m_deviceProxies.end()) {
        DeviceProxy *proxy = device.value();
        graph->m_deviceProxies.erase(device);
        if (proxy) {
            spa_hook_remove(&proxy->listener);
            if (proxy->proxy)
                pw_proxy_destroy(reinterpret_cast<pw_proxy *>(proxy->proxy));
            delete proxy;
        }
    }
    const uint64_t epoch = graph->m_epoch.load(std::memory_order_acquire);
    QMetaObject::invokeMethod(graph, [graph, id, epoch] {
        if (epoch != graph->m_epoch.load(std::memory_order_acquire))
            return;
    }, Qt::QueuedConnection);
    graph->removeMetadata(id);
    graph->removeNode(id);
    graph->removePort(id);
    graph->removeLink(id);
    graph->removeDevice(id);
}

void PipeWireGraph::onCoreError(void *data, uint32_t id, int, int res, const char *message) {
    auto *graph = static_cast<PipeWireGraph *>(data);
    if (!graph)
        return;
    const QString text = QString::fromUtf8(message ? message : "PipeWire error");
    const bool noisyLifecycle = text.startsWith(QStringLiteral("unknown resource"))
                                || text.startsWith(QStringLiteral("enum params"));
    // Object lifecycle errors (for example a node disappearing while its
    // params are being enumerated) are delivered as core errors with id 0 on
    // some PipeWire versions. They are not a lost connection and must not
    // disable routing. Only a broken transport does that.
    const bool disconnected = (id == 0) && (res == -EPIPE || res == -ECONNRESET);
    const uint64_t epoch = graph->m_epoch.load(std::memory_order_acquire);
    emit graph->coreErrorQueued(text, disconnected, noisyLifecycle, epoch);
}

void PipeWireGraph::handleCoreError(const QString &text, bool disconnected,
                                    bool noisyLifecycle, quint64 epoch) {
    if (m_stopping || epoch != m_epoch.load(std::memory_order_acquire))
        return;
    if (disconnected && m_connected) {
        m_connected = false;
        emit connectedChanged();
    }
    if (!noisyLifecycle || qEnvironmentVariableIsSet("PEACEPIPE_DEBUG_GRAPH"))
        emit errorOccurred(text);
}

void PipeWireGraph::onNodeInfo(void *data, const pw_node_info *info) {
    auto *proxy = static_cast<NodeProxy *>(data);
    if (!proxy || !proxy->graph || !info)
        return;
    GraphNode node = proxy->nodeInfo;
    node.id = proxy->id;
    // Param-only updates can contain a non-null empty dict. Replacing
    // properties then loses card.profile.device and hides every jack.
    if (info->change_mask & PW_NODE_CHANGE_MASK_PROPS) {
        node.properties = dictToJson(info->props);
        const auto deviceId = dictValue(info->props, PW_KEY_DEVICE_ID);
        if (!deviceId.isEmpty())
            node.deviceId = deviceId;
    }
    const QString serial = dictValue(info->props, PW_KEY_OBJECT_SERIAL);
    if (!serial.isEmpty())
        node.serial = serial;
    const QString name = dictValue(info->props, PW_KEY_NODE_NAME);
    if (!name.isEmpty())
        node.name = name;
    const QString description = dictValue(info->props, PW_KEY_NODE_DESCRIPTION);
    if (!description.isEmpty())
        node.description = description;
    node.isVirtual = dictValue(info->props, PW_KEY_NODE_VIRTUAL) == QStringLiteral("true")
                     || dictValue(info->props, "peacepipe.owner") == QStringLiteral("true")
                     || node.isVirtual;
    proxy->nodeInfo = node;
    proxy->graph->publishNode(node);
}

void PipeWireGraph::onNodeParam(void *data, int, uint32_t id, uint32_t, uint32_t,
                                const spa_pod *param) {
    auto *proxy = static_cast<NodeProxy *>(data);
    if (!proxy || !proxy->graph || !param)
        return;
    GraphNode node = proxy->nodeInfo;
    node.id = proxy->id;
    if (SPA_POD_TYPE(param) != SPA_TYPE_Object)
        return;
    const auto *object = reinterpret_cast<const spa_pod_object *>(param);
    spa_pod_prop *property = nullptr;
    SPA_POD_OBJECT_FOREACH(object, property) {
        if (id == SPA_PARAM_Props) {
            switch (property->key) {
            case SPA_PROP_mute: {
                bool value = false;
                if (spa_pod_get_bool(&property->value, &value) == 0)
                    node.muted = value;
                break;
            }
            case SPA_PROP_volume: {
                float value = 0.0F;
                if (node.channelVolumes.isEmpty() && spa_pod_get_float(&property->value, &value) == 0)
                    node.volume = value;
                break;
            }
            case SPA_PROP_channelVolumes: {
                std::array<float, SPA_AUDIO_MAX_CHANNELS> values{};
                const uint32_t count = spa_pod_copy_array(&property->value, SPA_TYPE_Float,
                                                          values.data(), values.size());
                QJsonArray array;
                for (uint32_t i = 0; i < count; ++i)
                    array.append(values[i]);
                node.setChannelLevels(array);
                break;
            }
            case SPA_PROP_channelMap: {
                uint32_t count = 0;
                const void *data = spa_pod_get_array(&property->value, &count);
                const uint32_t childType = SPA_POD_ARRAY_VALUE_TYPE(&property->value);
                QJsonArray array;
                if (data && childType == SPA_TYPE_Id) {
                    const auto *ids = static_cast<const uint32_t *>(data);
                    for (uint32_t i = 0; i < count; ++i)
                        array.append(static_cast<qint64>(ids[i]));
                } else if (data && childType == SPA_TYPE_String) {
                    const auto *bytes = static_cast<const char *>(data);
                    const size_t stride = spa_pod_type_size(childType);
                    for (uint32_t i = 0; i < count; ++i)
                        array.append(QString::fromUtf8(bytes + i * stride));
                }
                node.channelNames = array;
                break;
            }
            default:
                break;
            }
        } else if (id == SPA_PARAM_Format && property->key == SPA_FORMAT_AUDIO_rate) {
            int rate = 0;
            if (spa_pod_get_int(&property->value, &rate) == 0)
                node.sampleRate = rate;
        }
    }
    proxy->nodeInfo = node;
    proxy->graph->publishNode(node);
}

void PipeWireGraph::publishNode(const GraphNode &node) {
    const uint64_t epoch = m_epoch.load(std::memory_order_acquire);
    QMetaObject::invokeMethod(this, [this, node, epoch] {
        if (m_stopping || epoch != m_epoch.load(std::memory_order_acquire))
            return;
        const auto previous = m_nodes.constFind(node.id);
        const bool added = previous == m_nodes.constEnd();
        bool routingRelevant = added;
        if (!added) {
            const GraphNode &old = previous.value();
            routingRelevant = old.name != node.name
                || old.mediaClass != node.mediaClass
                || old.applicationName != node.applicationName
                || old.deviceName != node.deviceName || old.deviceId != node.deviceId
                || old.properties.value("card.profile.device") != node.properties.value("card.profile.device")
                || old.isStream != node.isStream || old.isPlayback != node.isPlayback
                || old.isCapture != node.isCapture || old.isSink != node.isSink
                || old.isSource != node.isSource;
        }
        m_nodes.insert(node.id, node);
        if (routingRelevant)
            emit graphStructureChanged();
        else
            emit graphNodeParametersChanged(node.id);
        emit graphChanged();
    }, Qt::QueuedConnection);
}

void PipeWireGraph::publishPort(const GraphPort &port) {
    const uint64_t epoch = m_epoch.load(std::memory_order_acquire);
    QMetaObject::invokeMethod(this, [this, port, epoch] {
        if (m_stopping || epoch != m_epoch.load(std::memory_order_acquire))
            return;
        m_ports.insert(port.id, port);
        // Port format changes are rare and routing-relevant.
        emit graphStructureChanged();
        emit graphChanged();
    }, Qt::QueuedConnection);
}

void PipeWireGraph::publishLink(const GraphLink &link) {
    const uint64_t epoch = m_epoch.load(std::memory_order_acquire);
    QMetaObject::invokeMethod(this, [this, link, epoch] {
        if (m_stopping || epoch != m_epoch.load(std::memory_order_acquire))
            return;
        m_links.insert(link.id, link);
        // Link state transitions are routing-relevant even when the id is not
        // new; clients need the latest negotiated state.
        emit graphStructureChanged();
        emit graphChanged();
    }, Qt::QueuedConnection);
}

void PipeWireGraph::publishDevice(const GraphDevice &device) {
    const uint64_t epoch = m_epoch.load(std::memory_order_acquire);
    QMetaObject::invokeMethod(this, [this, device, epoch] {
        if (m_stopping || epoch != m_epoch.load(std::memory_order_acquire))
            return;
        m_devices.insert(device.id, device);
        // Profile/route changes are infrequent and affect available controls.
        emit graphStructureChanged();
        emit graphChanged();
    }, Qt::QueuedConnection);
}

void PipeWireGraph::removeNode(uint32_t id) {
    const uint64_t epoch = m_epoch.load(std::memory_order_acquire);
    QMetaObject::invokeMethod(this, [this, id, epoch] {
        if (m_stopping || epoch != m_epoch.load(std::memory_order_acquire))
            return;
        const auto node = m_nodes.take(id);
        if (node.id) {
            emit nodeRemoved(id, node.name);
            emit graphStructureChanged();
            emit graphChanged();
        }
    }, Qt::QueuedConnection);
}

void PipeWireGraph::removePort(uint32_t id) {
    const uint64_t epoch = m_epoch.load(std::memory_order_acquire);
    QMetaObject::invokeMethod(this, [this, id, epoch] {
        if (m_stopping || epoch != m_epoch.load(std::memory_order_acquire))
            return;
        if (m_ports.remove(id)) {
            emit graphStructureChanged();
            emit graphChanged();
        }
    }, Qt::QueuedConnection);
}

void PipeWireGraph::removeLink(uint32_t id) {
    const uint64_t epoch = m_epoch.load(std::memory_order_acquire);
    QMetaObject::invokeMethod(this, [this, id, epoch] {
        if (m_stopping || epoch != m_epoch.load(std::memory_order_acquire))
            return;
        if (m_links.remove(id)) {
            emit graphStructureChanged();
            emit graphChanged();
        }
    }, Qt::QueuedConnection);
}

void PipeWireGraph::removeDevice(uint32_t id) {
    const uint64_t epoch = m_epoch.load(std::memory_order_acquire);
    QMetaObject::invokeMethod(this, [this, id, epoch] {
        if (m_stopping || epoch != m_epoch.load(std::memory_order_acquire))
            return;
        if (m_devices.remove(id)) {
            emit graphStructureChanged();
            emit graphChanged();
        }
    }, Qt::QueuedConnection);
}
} // namespace peacepipe
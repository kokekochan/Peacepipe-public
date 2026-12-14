#pragma once

#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <QString>

#include <pipewire/pipewire.h>

#include <atomic>

namespace peacepipe {

struct GraphNode {
    uint32_t id = 0;
    QString serial;
    QString name;
    QString description;
    QString mediaClass;
    QString applicationName;
    QString deviceName;
    QString deviceId;
    QString deviceSerial;
    bool isStream = false;
    bool isPlayback = false;
    bool isCapture = false;
    bool isSink = false;
    bool isSource = false;
    bool isVirtual = false;
    double volume = 0.0;
    bool muted = false;
    int sampleRate = 0;
    int channels = 0;
    QJsonArray channelVolumes;
    QJsonArray channelNames;
    QJsonObject properties;

    int profileDevice() const;
    void setChannelLevels(const QJsonArray &levels);
    QVector<double> levelsAtVolume(double level) const;
    bool isPeacepipe() const;
    bool isForeignProcessor() const;
    bool canRoute(bool playback) const;
    QJsonObject toJson() const;
};

struct GraphPort {
    uint32_t id = 0;
    uint32_t nodeId = 0;
    QString name;
    QString direction;
    QString channel;
    QString format;
    QJsonObject properties;

    QJsonObject toJson() const;
};

struct GraphLink {
    uint32_t id = 0;
    uint32_t outputNode = 0;
    uint32_t inputNode = 0;
    uint32_t outputPort = 0;
    uint32_t inputPort = 0;
    QString state;
    bool peacepipeOwned = false;
    bool passive = false;
    QJsonObject properties;

    QJsonObject toJson() const;
};

struct GraphDevice {
    uint32_t id = 0;
    QString name;
    QString description;
    QString api;
    QString bus;
    QString formFactor;
    bool isBluetooth = false;
    QJsonArray profiles;
    QJsonArray routes;
    QHash<int, QJsonObject> activeRoutes; // profile device -> selected Route
    QJsonObject mixerRoute(const GraphNode &node) const;
    GraphNode mixerNode(GraphNode node) const;
    QJsonArray selectableRoutes(const QHash<uint32_t, GraphNode> &nodes) const;
    QJsonObject properties;

    QJsonObject toJson() const;
};

class PipeWireGraph : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool connected READ connected NOTIFY connectedChanged)

public:
    explicit PipeWireGraph(QObject *parent = nullptr);
    ~PipeWireGraph() override;

    bool start(QString *error = nullptr);
    void stop();
    bool connected() const { return m_connected; }
    QString defaultSinkName() const { return m_defaults.value(QStringLiteral("sink")); }
    QString defaultSourceName() const { return m_defaults.value(QStringLiteral("source")); }
    QJsonObject snapshotJson() const;
    QStringList foreignProcessors() const;
    QHash<uint32_t, GraphNode> nodes() const { return m_nodes; }
    QHash<uint32_t, GraphPort> ports() const { return m_ports; }
    QHash<uint32_t, GraphLink> links() const { return m_links; }
    QHash<uint32_t, GraphDevice> devices() const { return m_devices; }
    int activeSampleRate() const;

    GraphNode mixerNode(uint32_t nodeId) const;
    bool setNodeVolume(uint32_t nodeId, double volume);
    bool setNodeChannelVolumes(uint32_t nodeId, const QVector<double> &volumes);
    bool setNodeMute(uint32_t nodeId, bool muted);
    void setNodeParamValues(uint32_t nodeId, const QVector<QPair<QString, double>> &values);
    uint32_t findNodeByName(const QString &name) const;
    uint32_t findPort(uint32_t nodeId, const QString &name) const;
    QVector<uint32_t> nodePorts(uint32_t nodeId, const QString &direction = {}) const;
    bool setDefaultNode(uint32_t nodeId, bool playback);
    bool setDefaultSink(uint32_t id) { return setDefaultNode(id, true); }
    bool setDefaultSource(uint32_t id) { return setDefaultNode(id, false); }
    bool moveStream(uint32_t streamNodeId, uint32_t targetNodeId);

    // Device controls are explicit user/API actions. They never run as a
    // side effect of graph discovery.
    bool setDeviceProfile(uint32_t deviceId, int index, bool save, QString *error = nullptr);
    bool setClockSettings(int sampleRate, int quantum, int minQuantum, int maxQuantum,
                          QString *error = nullptr);
    bool setNodeLatencyNs(uint32_t nodeId, int latencyNs, QString *error = nullptr);
    bool setDeviceRoute(uint32_t deviceId, int index, const QString &direction,
                        bool save, QString *error = nullptr, uint32_t nodeId = 0);

    // Routing is restricted to links tagged as Peacepipe-owned. The link
    // factory itself is native libpipewire, not a subprocess.
    uint32_t createLink(uint32_t outputNode, uint32_t inputNode,
                        const QString &outputPort = {}, const QString &inputPort = {},
                        bool peacepipeOwned = true, QString *error = nullptr,
                        bool passive = false, bool automatic = false);
    bool destroyLink(uint32_t linkId, bool peacepipeOnly = true, QString *error = nullptr);
    int destroyPeacepipeLinks(uint32_t nodeId);
    uint32_t createVirtualSink(const QString &name, const QString &description,
                               int channels = 2, QString *error = nullptr);
    uint32_t createVirtualSource(const QString &name, const QString &description,
                                 int channels = 2, QString *error = nullptr);
    bool destroyVirtualNode(uint32_t nodeId, QString *error = nullptr);

    // Internal proxy callbacks. They are public only to keep the C callback
    // shims small; callers must use the routing API above.
    void virtualProxyBound(uint32_t id, pw_proxy *proxy);
    void virtualProxyRemoved(pw_proxy *proxy);
    void linkProxyBound(uint32_t id, pw_proxy *proxy);
    void linkProxyRemoved(pw_proxy *proxy);

signals:
    void connectedChanged();
    void graphChanged();
    // Emitted for routing-relevant topology changes, not for ordinary node
    // volume/mute/sample-rate property updates.
    void graphStructureChanged();
    void nodeRemoved(uint32_t id, const QString &name);
    // A parameter-only update to an existing node. Control clients can merge
    // this delta instead of serializing the entire graph.
    void graphNodeParametersChanged(uint32_t nodeId);
    void coreErrorQueued(const QString &text, bool disconnected,
                         bool noisyLifecycle, quint64 epoch);
    void errorOccurred(const QString &message);

private:
    bool writeMixerProps(uint32_t nodeId, const spa_pod *props);
    bool writeRoute(uint32_t deviceId, int index, int endpoint, spa_direction direction,
                    bool save, const spa_pod *props = nullptr);
    uint32_t createVirtualDevice(const QString &name, const QString &description,
                                 int channels, bool source, QString *error);
    struct NodeProxy;
    struct MetadataProxy;
    struct PortProxy;
    struct LinkProxy;
    struct DeviceProxy;
    static void onRegistryGlobal(void *data, uint32_t id, uint32_t permissions,
                                 const char *type, uint32_t version, const spa_dict *props);
    static void onRegistryGlobalRemove(void *data, uint32_t id);
    static void onCoreError(void *data, uint32_t id, int seq, int res, const char *message);
    static void onNodeInfo(void *data, const pw_node_info *info);
    static void onNodeParam(void *data, int seq, uint32_t id, uint32_t index,
                            uint32_t next, const spa_pod *param);
    static void onPortInfo(void *data, const pw_port_info *info);
    static void onLinkInfo(void *data, const pw_link_info *info);
    static void onDeviceInfo(void *data, const pw_device_info *info);
    static void onDeviceParam(void *data, int seq, uint32_t id, uint32_t index,
                              uint32_t next, const spa_pod *param);
    static int onMetadataProperty(void *data, uint32_t subject, const char *key,
                                  const char *type, const char *value);

    void removeNode(uint32_t id);
    void removePort(uint32_t id);
    void removeLink(uint32_t id);
    void removeMetadata(uint32_t id);
    void removeDevice(uint32_t id);
    void handleCoreError(const QString &text, bool disconnected,
                         bool noisyLifecycle, quint64 epoch);
    void publishNode(const GraphNode &node);
    void publishPort(const GraphPort &port);
    void publishLink(const GraphLink &link);
    void publishDevice(const GraphDevice &device);
    MetadataProxy *metadataNamed(const QString &name) const;
    void addPortProxy(uint32_t id, const spa_dict *props);
    void addLinkProxy(uint32_t id, const spa_dict *props);
    void addDeviceProxy(uint32_t id, const spa_dict *props);

    pw_thread_loop *m_loop = nullptr;
    pw_context *m_context = nullptr;
    pw_core *m_core = nullptr;
    pw_registry *m_registry = nullptr;
    spa_hook m_registryListener{};
    spa_hook m_coreListener{};
    QHash<uint32_t, NodeProxy *> m_proxies;
    QHash<uint32_t, MetadataProxy *> m_metadata;
    QHash<uint32_t, PortProxy *> m_portProxies;
    QHash<uint32_t, LinkProxy *> m_linkProxies;
    QHash<uint32_t, DeviceProxy *> m_deviceProxies;
    QHash<pw_proxy *, uint32_t> m_virtualNodes;
    // A client-local proxy ID and an unrelated global registry ID may
    // have the same number. Only the bound ID identifies a link.
    QHash<pw_proxy *, uint32_t> m_linkFactoryProxies;
    QHash<uint32_t, GraphNode> m_nodes;
    QHash<uint32_t, GraphPort> m_ports;
    QHash<uint32_t, GraphLink> m_links;
    QHash<uint32_t, GraphDevice> m_devices;
    QHash<QString, QString> m_defaults;
    bool m_connected = false;
    bool m_stopping = false;
    std::atomic<uint64_t> m_epoch{0};
};

} // namespace peacepipe
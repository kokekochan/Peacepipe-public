#pragma once

#include "peacepipe/models.h"

#include <QJsonObject>
#include <QLocalSocket>
#include <QObject>
#include <QTimer>
#include <QUrl>
#include <QVariantList>

namespace peacepipe {

class IpcClient : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool connected READ connected NOTIFY connectedChanged)
    Q_PROPERTY(int revision READ revision NOTIFY stateChanged)
    Q_PROPERTY(QJsonObject state READ state NOTIFY stateChanged)
    Q_PROPERTY(QJsonObject graph READ graph NOTIFY graphChanged)
    Q_PROPERTY(QVariantList meters READ meters NOTIFY metersChanged)
    Q_PROPERTY(QVariantList spectrum READ spectrum NOTIFY metersChanged)

public:
    explicit IpcClient(QObject *parent = nullptr);
    ~IpcClient() override;

    bool connected() const { return m_connected; }
    int revision() const { return m_revision; }
    QJsonObject state() const { return m_state; }
    QJsonObject graph() const { return m_graph; }
    QVariantList meters() const { return m_meters; }
    QVariantList spectrum() const { return m_spectrum; }

    Q_INVOKABLE void connectToDaemon();
    Q_INVOKABLE void disconnectFromDaemon();
    Q_INVOKABLE int request(const QString &method, const QJsonObject &arguments = {});
    Q_INVOKABLE int get(const QString &path);
    Q_INVOKABLE int set(const QString &path, const QJsonValue &value);

    static QString defaultSocketPath();

signals:
    void connectedChanged();
    void stateChanged();
    void graphChanged();
    void metersChanged();
    void responseReceived(int id, const QJsonObject &response);
    void errorOccurred(const QString &message);

private:
    void send(const QJsonObject &message);
    void readMessages();
    void scheduleReconnect();

    QLocalSocket m_socket;
    QByteArray m_buffer;
    QTimer m_reconnect;
    int m_nextId = 1;
    int m_revision = 0;
    bool m_connected = false;
    QJsonObject m_state;
    QJsonObject m_graph;
    QVariantList m_meters;
    QVariantList m_spectrum;
};

} // namespace peacepipe
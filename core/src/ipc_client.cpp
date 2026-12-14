#include "peacepipe/ipc_client.h"

#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QStandardPaths>

namespace peacepipe {

QString IpcClient::defaultSocketPath() {
    const QString runtime = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
    return QDir(runtime).filePath(QStringLiteral("peacepipe/control.sock"));
}

IpcClient::IpcClient(QObject *parent)
    : QObject(parent) {
    m_reconnect.setSingleShot(true);
    m_reconnect.setInterval(500);
    connect(&m_reconnect, &QTimer::timeout, this, &IpcClient::connectToDaemon);
    connect(&m_socket, &QLocalSocket::connected, this, [this] {
        m_connected = true;
        m_reconnect.stop();
        m_reconnect.setInterval(500);
        emit connectedChanged();
        // The daemon sends state and graph together in its hello.
    });
    connect(&m_socket, &QLocalSocket::disconnected, this, [this] {
        m_connected = false;
        m_revision = 0;
        m_buffer.clear();
        emit connectedChanged();
        scheduleReconnect();
    });
    connect(&m_socket, &QLocalSocket::errorOccurred, this, [this](QLocalSocket::LocalSocketError) {
        m_connected = false;
        emit connectedChanged();
        scheduleReconnect();
    });
    connect(&m_socket, &QLocalSocket::readyRead, this, &IpcClient::readMessages);
}

IpcClient::~IpcClient() {
    m_reconnect.stop();
    m_reconnect.disconnect();
    m_socket.disconnect(this);
    m_socket.abort();
}

void IpcClient::connectToDaemon() {
    if (m_socket.state() == QLocalSocket::ConnectedState
        || m_socket.state() == QLocalSocket::ConnectingState)
        return;
    m_socket.connectToServer(defaultSocketPath(), QIODevice::ReadWrite);
}

void IpcClient::disconnectFromDaemon() {
    m_reconnect.stop();
    m_socket.disconnectFromServer();
}

int IpcClient::request(const QString &method, const QJsonObject &arguments) {
    const int id = m_nextId++;
    QJsonObject message{{QStringLiteral("id"), id}, {QStringLiteral("method"), method}};
    if (!arguments.isEmpty())
        message.insert(QStringLiteral("params"), arguments);
    send(message);
    return id;
}

int IpcClient::get(const QString &path) {
    return request(QStringLiteral("state.get"), {{QStringLiteral("path"), path}});
}

int IpcClient::set(const QString &path, const QJsonValue &value) {
    return request(QStringLiteral("state.set"),
                   {{QStringLiteral("path"), path}, {QStringLiteral("value"), value}});
}

void IpcClient::send(const QJsonObject &message) {
    if (m_socket.state() != QLocalSocket::ConnectedState)
        return;
    m_socket.write(QJsonDocument(message).toJson(QJsonDocument::Compact));
    m_socket.write("\n");
    m_socket.flush();
}

void IpcClient::readMessages() {
    m_buffer.append(m_socket.readAll());
    // A malicious peer cannot make the UI allocate without bound.
    if (m_buffer.size() > 8 * 1024 * 1024) {
        m_buffer.clear();
        m_socket.disconnectFromServer();
        return;
    }
    int newline = -1;
    while ((newline = m_buffer.indexOf('\n')) >= 0) {
        const QByteArray line = m_buffer.left(newline).trimmed();
        m_buffer.remove(0, newline + 1);
        if (line.isEmpty())
            continue;
        const QJsonDocument document = QJsonDocument::fromJson(line);
        if (!document.isObject())
            continue;
        const QJsonObject message = document.object();
        if (message.contains(QStringLiteral("id")))
            emit responseReceived(message.value(QStringLiteral("id")).toInt(), message);
        if (message.value(QStringLiteral("event")).toString() == QStringLiteral("graph.changed")) {
            m_graph = message.value(QStringLiteral("graph")).toObject();
            emit graphChanged();
            continue;
        }
        if (message.value(QStringLiteral("event")).toString()
            == QStringLiteral("graph.parameters")) {
            QJsonArray nodes = m_graph.value(QStringLiteral("nodes")).toArray();
            const QJsonArray updates = message.value(QStringLiteral("nodes")).toArray();
            for (const QJsonValue &value : updates) {
                const QJsonObject update = value.toObject();
                const int id = update.value(QStringLiteral("id")).toInt();
                for (int i = 0; i < nodes.size(); ++i) {
                    if (nodes.at(i).toObject().value(QStringLiteral("id")).toInt() == id) {
                        nodes[i] = update;
                        break;
                    }
                }
            }
            m_graph.insert(QStringLiteral("nodes"), nodes);
            emit graphChanged();
            continue;
        }
        if (message.value(QStringLiteral("event")).toString() == QStringLiteral("meters")) {
            m_meters = message.value(QStringLiteral("meters")).toArray().toVariantList();
            m_spectrum = message.value(QStringLiteral("spectrum")).toArray().toVariantList();
            emit metersChanged();
            continue;
        }
        if (message.contains(QStringLiteral("graph"))) {
            m_graph = message.value(QStringLiteral("graph")).toObject();
            emit graphChanged();
        }
        if (message.contains(QStringLiteral("state"))) {
            m_revision = message.value(QStringLiteral("revision")).toInt();
            m_state = message.value(QStringLiteral("state")).toObject();
            emit stateChanged();
        }
    }
}

void IpcClient::scheduleReconnect() {
    if (!m_reconnect.isActive())
        m_reconnect.start();
}
} // namespace peacepipe

#include "peacepipe/ipc_client.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QLocalServer>
#include <QLocalSocket>
#include <QStandardPaths>
#include <QTextStream>
#include <QUrl>

using namespace peacepipe;

namespace {
void usage() {
    QTextStream(stdout)
        << "Usage: peacepipe-ctl [--socket PATH] <command> [args]\n"
        << "Commands: get, apply, graph, ping, toggle, set-enabled, set-prevent-clipping,\n"
        << "          set-preamp, set-band, set-freq, set-q, scale, store, recall,\n"
        << "          set-preset, save-preset, delete-preset, reset, shutdown,\n"
        << "          graph-routing, routing-enable on|off, route-sink NODE,\n"
        << "          route-source NODE, volume NODE VALUE, mute NODE 0|1,\n"
        << "          default-sink NODE, default-source NODE, move-stream NODE TARGET|default,\n"
        << "          record [FOLDER], stop-recording,\n"
        << "          mode normal|advanced, layout 10|15|31, set-headroom legacy|combined, effect-add TYPE,\n"
        << "          effect-remove ID, effect-move ID INDEX, effect-enable ID 0|1,\n"
        << "          effect-param ID KEY VALUE, snapshot-save NAME, snapshot-recall NAME,\n"
        << "          import-file PATH, export-apo PATH, import-easyeffects PATH,\n"
        << "          import-peace-automation PATH, undo, redo\n";
}

QJsonValue numberOrString(const QString &text) {
    bool ok = false;
    const double value = text.toDouble(&ok);
    return ok ? QJsonValue(value) : QJsonValue(text);
}

QJsonObject requestFor(const QStringList &arguments) {
    if (arguments.isEmpty())
        return {};
    const QString command = arguments[0];
    QJsonObject request;
    QJsonObject params;
    if (command == QStringLiteral("get"))
        request[QStringLiteral("method")] = QStringLiteral("get");
    else if (command == QStringLiteral("undo") || command == QStringLiteral("redo")) {
        request[QStringLiteral("method")] = command == QStringLiteral("undo")
                                                 ? QStringLiteral("eq.undo")
                                                 : QStringLiteral("eq.redo");
    } else if (command == QStringLiteral("layout") && arguments.size() >= 2) {
        request[QStringLiteral("method")] = QStringLiteral("eq.setLayout");
        params[QStringLiteral("count")] = arguments[1].toInt();
    } else if (command == "record" && arguments.size() <= 2) {
        request["method"] = "recording.start";
        if (arguments.size() == 2) {
            const auto path = QFileInfo(arguments[1]).absoluteFilePath();
            params["folder"] = QUrl::fromLocalFile(path).toString(QUrl::FullyEncoded);
        }
    } else if (command == "stop-recording" && arguments.size() == 1) {
        request["method"] = "recording.stop";
    } else if (command == QStringLiteral("mode") && arguments.size() == 2) {
        request[QStringLiteral("method")] = QStringLiteral("settings.setMode");
        params[QStringLiteral("mode")] = arguments[1];
    } else if (command == QStringLiteral("set-headroom") && arguments.size() >= 2) {
        request[QStringLiteral("method")] = QStringLiteral("eq.setHeadroomMode");
        params[QStringLiteral("mode")] = arguments[1];
    } else if (command == QStringLiteral("effect-add") && arguments.size() >= 2) {
        request[QStringLiteral("method")] = QStringLiteral("effects.add");
        params[QStringLiteral("type")] = arguments[1];
    } else if (command == QStringLiteral("effect-remove") && arguments.size() >= 2) {
        request[QStringLiteral("method")] = QStringLiteral("effects.remove");
        params[QStringLiteral("id")] = arguments[1];
    } else if (command == QStringLiteral("effect-move") && arguments.size() >= 3) {
        request[QStringLiteral("method")] = QStringLiteral("effects.move");
        params[QStringLiteral("id")] = arguments[1];
        params[QStringLiteral("index")] = arguments[2].toInt();
    } else if (command == QStringLiteral("effect-enable") && arguments.size() >= 3) {
        request[QStringLiteral("method")] = QStringLiteral("effects.setEnabled");
        params[QStringLiteral("id")] = arguments[1];
        params[QStringLiteral("enabled")] = arguments[2];
    } else if (command == QStringLiteral("effect-param") && arguments.size() >= 4) {
        request[QStringLiteral("method")] = QStringLiteral("effects.setParam");
        params[QStringLiteral("id")] = arguments[1];
        params[QStringLiteral("key")] = arguments[2];
        params[QStringLiteral("value")] = numberOrString(arguments[3]);
    } else if (command == QStringLiteral("snapshot-save") && arguments.size() >= 2) {
        request[QStringLiteral("method")] = QStringLiteral("snapshots.save");
        params[QStringLiteral("name")] = arguments.mid(1).join(' ');
    } else if (command == QStringLiteral("snapshot-recall") && arguments.size() >= 2) {
        request[QStringLiteral("method")] = QStringLiteral("snapshots.recall");
        params[QStringLiteral("name")] = arguments.mid(1).join(' ');
    } else if (command == QStringLiteral("import-file") && arguments.size() >= 2) {
        request[QStringLiteral("method")] = QStringLiteral("import.file");
        params[QStringLiteral("path")] = arguments[1];
    } else if (command == QStringLiteral("export-apo") && arguments.size() >= 2) {
        request[QStringLiteral("method")] = QStringLiteral("export.apo");
        params[QStringLiteral("path")] = arguments[1];
    } else if (command == QStringLiteral("import-easyeffects") && arguments.size() >= 2) {
        request[QStringLiteral("method")] = QStringLiteral("migration.easyEffects");
        params[QStringLiteral("path")] = arguments[1];
    } else if (command == QStringLiteral("import-peace-automation") && arguments.size() >= 2) {
        request[QStringLiteral("method")] = QStringLiteral("migration.peaceAutomation");
        params[QStringLiteral("path")] = arguments[1];
    } else if (command == QStringLiteral("graph") || command == QStringLiteral("graph-routing"))
        request[QStringLiteral("method")] = command == QStringLiteral("graph")
                                                 ? QStringLiteral("graph.get")
                                                 : QStringLiteral("routing.status");
    else if (command == QStringLiteral("routing-enable") && arguments.size() >= 2) {
        request[QStringLiteral("method")] = QStringLiteral("routing.setEnabled");
        params[QStringLiteral("enabled")] = arguments[1];
    } else if ((command == QStringLiteral("route-sink") || command == QStringLiteral("route-source")
                || command == QStringLiteral("default-sink")
                || command == QStringLiteral("default-source")) && arguments.size() >= 2) {
        if (command == QStringLiteral("route-sink"))
            request[QStringLiteral("method")] = QStringLiteral("routing.setTargetSink");
        else if (command == QStringLiteral("route-source"))
            request[QStringLiteral("method")] = QStringLiteral("routing.setTargetSource");
        else if (command == QStringLiteral("default-sink"))
            request[QStringLiteral("method")] = QStringLiteral("mixer.setDefaultSink");
        else
            request[QStringLiteral("method")] = QStringLiteral("mixer.setDefaultSource");
        params[QStringLiteral("node")] = arguments[1].toInt();
    } else if (command == QStringLiteral("move-stream") && arguments.size() >= 3) {
        request[QStringLiteral("method")] = QStringLiteral("mixer.moveStream");
        params[QStringLiteral("node")] = arguments[1].toInt();
        bool ok = false;
        const auto target = arguments[2].toUInt(&ok);
        if (!ok && arguments[2] != QStringLiteral("default"))
            return {};
        params[QStringLiteral("target")] = qint64(target);
    } else if (command == QStringLiteral("volume") && arguments.size() >= 3) {
        request[QStringLiteral("method")] = QStringLiteral("mixer.setVolume");
        params[QStringLiteral("node")] = arguments[1].toInt();
        params[QStringLiteral("value")] = arguments[2].toDouble();
    } else if (command == QStringLiteral("mute") && arguments.size() >= 3) {
        request[QStringLiteral("method")] = QStringLiteral("mixer.setMute");
        params[QStringLiteral("node")] = arguments[1].toInt();
        params[QStringLiteral("muted")] = arguments[2];
    }
    else if (command == QStringLiteral("ping"))
        request[QStringLiteral("method")] = QStringLiteral("ping");
    else if (command == QStringLiteral("apply"))
        request[QStringLiteral("method")] = QStringLiteral("apply");
    else if (command == QStringLiteral("shutdown"))
        request[QStringLiteral("method")] = QStringLiteral("daemon.shutdown");
    else if (command == QStringLiteral("set-enabled") || command == QStringLiteral("set-prevent-clipping")) {
        if (arguments.size() < 2)
            return {};
        request[QStringLiteral("method")] = command == QStringLiteral("set-enabled")
                                                 ? QStringLiteral("set-enabled")
                                                 : QStringLiteral("set-prevent-clipping");
        params[QStringLiteral("value")] = arguments[1];
    } else if (command == QStringLiteral("set-preamp") || command == QStringLiteral("scale")) {
        if (arguments.size() < 2)
            return {};
        request[QStringLiteral("method")] = command;
        params[QStringLiteral("value")] = numberOrString(arguments[1]);
    } else if (command == QStringLiteral("set-band") || command == QStringLiteral("set-freq")
               || command == QStringLiteral("set-q")) {
        if (arguments.size() < 3)
            return {};
        request[QStringLiteral("method")] = command;
        params[QStringLiteral("index")] = arguments[1].toInt();
        params[command == QStringLiteral("set-band")
                   ? QStringLiteral("gain")
                   : command == QStringLiteral("set-freq") ? QStringLiteral("freq")
                                                             : QStringLiteral("q")] =
            numberOrString(arguments[2]);
    } else if (command == QStringLiteral("store") || command == QStringLiteral("recall")) {
        if (arguments.size() < 2)
            return {};
        request[QStringLiteral("method")] = command;
        params[QStringLiteral("slot")] = arguments[1];
    } else if (command == QStringLiteral("set-preset") || command == QStringLiteral("save-preset")
               || command == QStringLiteral("delete-preset")) {
        if (arguments.size() < 2)
            return {};
        request[QStringLiteral("method")] = command;
        params[QStringLiteral("name")] = arguments.mid(1).join(' ');
    } else if (command == QStringLiteral("toggle") || command == QStringLiteral("reset")) {
        request[QStringLiteral("method")] = command;
    } else {
        return {};
    }
    if (!params.isEmpty())
        request[QStringLiteral("params")] = params;
    request[QStringLiteral("id")] = 1;
    return request;
}
} // namespace

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("peacepipe-ctl"));
    QStringList arguments = app.arguments().mid(1);
    QString socketPath = IpcClient::defaultSocketPath();
    if (arguments.value(0) == QStringLiteral("--socket") && arguments.size() >= 2) {
        socketPath = arguments[1];
        arguments = arguments.mid(2);
    }
    if (arguments.isEmpty() || arguments[0] == QStringLiteral("--help")
        || arguments[0] == QStringLiteral("-h")) {
        usage();
        return arguments.isEmpty() ? 1 : 0;
    }
    const QJsonObject request = requestFor(arguments);
    if (request.isEmpty()) {
        usage();
        return 2;
    }

    QLocalSocket socket;
    socket.connectToServer(socketPath, QIODevice::ReadWrite);
    if (!socket.waitForConnected(2000)) {
        QTextStream(stderr) << "peacepipe-ctl: check systemctl --user status peacepipe.service. Socket error: " << socket.errorString() << '\n';
        return 1;
    }
    socket.write(QJsonDocument(request).toJson(QJsonDocument::Compact));
    socket.write("\n");
    socket.flush();

    QByteArray buffer;
    while (socket.waitForReadyRead(5000)) {
        buffer.append(socket.readAll());
        int newline = -1;
        while ((newline = buffer.indexOf('\n')) >= 0) {
            const QByteArray line = buffer.left(newline).trimmed();
            buffer.remove(0, newline + 1);
            if (line.isEmpty())
                continue;
            const QJsonObject response = QJsonDocument::fromJson(line).object();
            if (response.value(QStringLiteral("event")).toString() == QStringLiteral("hello"))
                continue;
            if (response.value(QStringLiteral("id")).toInt() != 1)
                continue;
            QTextStream(stdout) << QJsonDocument(response).toJson(QJsonDocument::Compact) << '\n';
            return response.value(QStringLiteral("ok")).toBool(false) ? 0 : 1;
        }
    }
    QTextStream(stderr) << "peacepipe-ctl: timed out waiting for daemon\n";
    return 1;
}
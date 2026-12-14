#include "audio_router.h"
#include "control_server.h"
#include "dsp_engine.h"
#include "peacepipe/ipc_client.h"
#include "peacepipe/state_store.h"
#include "paths.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QTextStream>
#include <QTimer>

#include <algorithm>
#include <memory>

using namespace peacepipe;

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("peacepiped"));
    app.setApplicationVersion(QStringLiteral("3.0.0"));

    const QStringList arguments = app.arguments();
    bool controlEq = false;
    bool dspEngine = false;
    bool manageRouting = false;
    int dspChannels = 2;
    bool migrate = false;
    bool dryRun = false;
    bool migrateOnly = false;
    bool initOnly = false;
    QString configDirectory;
    QString socketPath = defaultSocketPath();
    QString dspNodeName = QStringLiteral("peacepipe.dsp");
    QString targetSink;
    QString targetSource;
    QString error;
    for (int i = 1; i < arguments.size(); ++i) {
        const QString argument = arguments[i];
        if (argument == QStringLiteral("--control-eq"))
            controlEq = true;
        else if (argument == QStringLiteral("--dsp-engine"))
            dspEngine = true;
        else if (argument == QStringLiteral("--manage-routing"))
            manageRouting = true;
        else if (argument == QStringLiteral("--dsp-channels") && i + 1 < arguments.size())
            dspChannels = std::clamp(arguments[++i].toInt(), 1, DspEngine::kMaxChannels);
        else if (argument == QStringLiteral("--dsp-node-name") && i + 1 < arguments.size())
            dspNodeName = arguments[++i];
        else if (argument == QStringLiteral("--target-sink") && i + 1 < arguments.size())
            targetSink = arguments[++i];
        else if (argument == QStringLiteral("--target-source") && i + 1 < arguments.size())
            targetSource = arguments[++i];
        else if (argument == QStringLiteral("--migrate-legacy"))
            migrate = true;
        else if (argument == QStringLiteral("--dry-run"))
            dryRun = true;
        else if (argument == QStringLiteral("--migrate-only"))
            migrateOnly = true;
        else if (argument == QStringLiteral("--init-only"))
            initOnly = true;
        else if (argument == QStringLiteral("--config-dir") && i + 1 < arguments.size())
            configDirectory = arguments[++i];
        else if (argument == QStringLiteral("--socket") && i + 1 < arguments.size())
            socketPath = arguments[++i];
        else if (argument == QStringLiteral("--help")) {
            QTextStream(stdout) << "Usage: peacepiped [--control-eq] [--dsp-engine] [--manage-routing] "
                                   "[--dsp-node-name NAME] [--dsp-channels 1..8] "
                                   "[--target-sink NODE_NAME] [--target-source NODE_NAME] "
                                   "[--migrate-legacy [--dry-run]] "
                                   "[--init-only] [--config-dir PATH] [--socket PATH]\n";
            return 0;
        } else {
            QTextStream(stderr) << "Unknown argument: " << argument << '\n';
            return 2;
        }
    }

    if (controlEq && dspEngine) {
        QTextStream(stderr) << "Choose one EQ controller (--dsp-engine or --control-eq).\n";
        return 2;
    }
    StateStore store(configDirectory);
    if (migrate) {
        if (!store.migrateLegacy(dryRun, &error)) {
            QTextStream(stderr) << "Legacy migration failed: " << error << '\n';
            return 1;
        }
        if (dryRun) {
            QTextStream(stdout) << "Legacy state is valid and can be migrated.\n";
            return 0;
        }
        if (migrateOnly)
            return 0;
    } else if (QFileInfo::exists(store.filePath())) {
        if (!store.load(&error)) {
            QTextStream(stderr) << "Preserving invalid Peacepipe state: " << error << '\n';
            if (!dspEngine || initOnly)
                return 1;
            store.useRecoveryFile();
            QTextStream(stderr) << "Using " << (store.canSave() ? store.filePath()
                                                  : QStringLiteral("temporary Flat settings")) << '\n';
        }
    }

    if (initOnly) {
        if (!store.hasState())
            store.setState(EqState::flat());
        if (!store.save(&error)) {
            QTextStream(stderr) << "Cannot initialize Peacepipe state: " << error << '\n';
            return 1;
        }
        return 0;
    }

    PipeWireGraph graph;
    std::unique_ptr<DspEngine> engine;
    std::unique_ptr<DspEngine> captureEngine;
    if (dspEngine) {
        engine = std::make_unique<DspEngine>(dspChannels, dspNodeName);
        captureEngine = std::make_unique<DspEngine>(dspChannels, QStringLiteral("peacepipe.capture"));
    }
    AudioRouter router(&graph, engine.get(), captureEngine.get());
    ControlServer server(&store, &graph, engine.get(), &router, captureEngine.get());

    // Bind the single-instance socket before creating any PipeWire nodes or
    // changing routing. A losing process must have no side effects.
    if (!server.listen(socketPath, &error)) {
        QTextStream(stderr) << "Cannot listen on " << socketPath << ": " << error << '\n';
        return 1;
    }
    if (manageRouting && !engine) {
        QTextStream(stderr) << "--manage-routing requires --dsp-engine.\n";
        return 2;
    }
    if (controlEq && !store.hasState()) {
        QTextStream(stderr) << "Refusing to take over the live EQ without migrated state; "
                               "run --migrate-legacy first.\n";
        controlEq = false;
    }
    server.setControlEq(controlEq);
    if (!targetSink.isEmpty())
        router.setPlaybackTargetName(targetSink);
    if (!targetSource.isEmpty())
        router.setCaptureTargetName(targetSource);

    QTimer reconnectTimer;
    reconnectTimer.setSingleShot(true);
    bool reconnecting = true;
    int reconnectAttempt = 0;
    auto scheduleReconnect = [&](int delayMs) {
        if (reconnectTimer.isActive())
            return;
        reconnectTimer.start(delayMs);
    };
    auto retryAudio = [&](const QString &message) {
        if (reconnectAttempt == 0)
            QTextStream(stderr) << "Audio startup failed: " << message << ". Retrying.\n";
        const int delay = 500 * (1 << std::min(reconnectAttempt, 3));
        ++reconnectAttempt;
        scheduleReconnect(delay);
    };

    // pw_filter_connect returns before the registry sees the filter. Catch
    // startup failures that never registered a node (hence no nodeRemoved).
    QTimer registrationCheck;
    registrationCheck.setSingleShot(true);
    QObject::connect(&registrationCheck, &QTimer::timeout, &app, [&] {
        if (!graph.connected() || reconnectTimer.isActive())
            return;
        for (auto *filter : {engine.get(), captureEngine.get()}) {
            if (filter && !graph.findNodeByName(filter->nodeName())) {
                filter->stop();
                retryAudio(filter->nodeName() + " did not register with PipeWire");
                return;
            }
        }
        reconnectAttempt = 0;
    });

    // Keep IPC and any working filter alive during startup and repair. An
    // optional capture failure must never tear down a healthy playback path.
    auto startAudio = [&] {
        QString reconnectError;
        if (!graph.start(&reconnectError)) {
            graph.stop();
            retryAudio(reconnectError);
            return;
        }
        reconnecting = false;
        if (!engine)
            return;
        if (!engine->running()) {
            if (!engine->start(&reconnectError)) {
                retryAudio(reconnectError);
                return;
            }
            engine->setEqState(server.state());
            server.restoreConvolutionIrs();
        }
        if (manageRouting)
            router.setEnabled(true);
        if (captureEngine && !captureEngine->running()) {
            if (!captureEngine->start(&reconnectError)) {
                retryAudio(reconnectError);
                return;
            }
            captureEngine->setEqState(server.state());
        }
        registrationCheck.start(2000);
    };
    QObject::connect(&reconnectTimer, &QTimer::timeout, &app, startAudio);
    QObject::connect(&graph, &PipeWireGraph::nodeRemoved, &app,
                     [&](uint32_t, const QString &name) {
        // A session manager can remove one filter without disconnecting the
        // core. Reuse the startup path and leave the other filter running.
        if (reconnecting || !graph.connected())
            return;
        for (auto *filter : {engine.get(), captureEngine.get()}) {
            if (filter && filter->nodeName() == name) {
                filter->stop();
                scheduleReconnect(400);
            }
        }
    });
    QObject::connect(&router, &AudioRouter::statusChanged, &app, [&] {
        if (!reconnecting)
            manageRouting = router.enabled();
    });
    QObject::connect(&graph, &PipeWireGraph::connectedChanged, &app, [&] {
        if (graph.connected())
            return;
        if (reconnecting)
            return;
        reconnecting = true;
        registrationCheck.stop();
        reconnectTimer.stop();
        router.suspendForReconnect();
        if (engine)
            engine->stop();
        if (captureEngine)
            captureEngine->stop();
        graph.stop();
        reconnectAttempt = 0;
        scheduleReconnect(500);
    });
    startAudio();
    QObject::connect(&app, &QCoreApplication::aboutToQuit, &reconnectTimer, &QTimer::stop);
    QObject::connect(&app, &QCoreApplication::aboutToQuit, &server, &ControlServer::flush);
    QTextStream(stdout) << "peacepiped listening on " << socketPath << '\n';
    return app.exec();
}
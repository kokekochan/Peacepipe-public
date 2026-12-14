#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalSocket>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

#include "audio_router.h"
#include "control_server.h"
#include "dsp_engine.h"
#include "peacepipe/state_store.h"

using namespace peacepipe;

namespace {
class TestClient {
public:
    bool connectTo(const QString &path) {
        socket.connectToServer(path, QIODevice::ReadWrite);
        if (!socket.waitForConnected(1000))
            return false;
        QTest::qWait(100);
        const QJsonObject hello = read();
        return hello.value(QStringLiteral("event")).toString() == QStringLiteral("hello");
    }

    QJsonObject request(const QString &method, const QJsonObject &params = {}, int id = 1) {
        QJsonObject message{{QStringLiteral("id"), id}, {QStringLiteral("method"), method}};
        if (!params.isEmpty())
            message.insert(QStringLiteral("params"), params);
        socket.write(QJsonDocument(message).toJson(QJsonDocument::Compact));
        socket.write("\n");
        socket.flush();
        for (int i = 0; i < 10; ++i) {
            const QJsonObject response = read();
            if (response.value(QStringLiteral("id")).toInt() == id)
                return response;
        }
        return {};
    }

    QJsonObject read() {
        for (int i = 0; i < 50; ++i) {
            const int newline = buffer.indexOf('\n');
            if (newline >= 0) {
                const QByteArray line = buffer.left(newline).trimmed();
                buffer.remove(0, newline + 1);
                if (!line.isEmpty())
                    return QJsonDocument::fromJson(line).object();
            }
            if (socket.bytesAvailable() == 0) {
                QTest::qWait(10);
                if (socket.bytesAvailable() == 0)
                    continue;
            }
            buffer.append(socket.readAll());
        }
        return {};
    }

    QLocalSocket socket;
    QByteArray buffer;
};
} // namespace

class DaemonTests : public QObject {
    Q_OBJECT

private slots:
    void aPartialStereoPairIsNotMono() {
        GraphPort left;
        left.id = 70;
        left.name = "playback_FL";
        left.channel = "FL";
        GraphPort right;
        right.id = 55;
        right.name = "playback_FR";
        right.channel = "FR";
        QCOMPARE(AudioRouter::hardwareChannels({left}, 2).value("FR"), 0u);
        QCOMPARE(AudioRouter::hardwareChannels({right}, 0).value("FL"), 0u);
        auto pair = AudioRouter::hardwareChannels({right, left}, 2);
        QCOMPARE(pair.value("FL"), left.id);
        QCOMPARE(pair.value("FR"), right.id);
        left.channel.clear();
        right.channel.clear();
        QCOMPARE(AudioRouter::hardwareChannels({left}, 2).value("FR"), 0u);
        left.name = right.name = "driver-port";
        left.properties["port.id"] = "0";
        right.properties["port.id"] = "1";
        pair = AudioRouter::hardwareChannels({right, left}, 2);
        QCOMPARE(pair.value("FL"), left.id);
        QCOMPARE(pair.value("FR"), right.id);
        left.channel = "MONO";
        pair = AudioRouter::hardwareChannels({left}, 1);
        QCOMPARE(pair.value("FL"), left.id);
        QCOMPARE(pair.value("FR"), left.id);
    }

    void headphoneJackSharesSpeakerSink() {
        GraphDevice card;
        card.id = 42;
        card.properties["currentProfile"] = QJsonObject{{"index", 3}};
        GraphNode sink;
        sink.id = 75;
        sink.deviceId = "42";
        sink.isSink = true;
        sink.properties["card.profile.device"] = "2";
        QJsonObject port{{"index", 5}, {"name", "analog-output-headphones"},
                         {"direction", "Output"}, {"available", "yes"},
                         {"profiles", QJsonArray{3}}, {"devices", QJsonArray{2}}};
        card.routes.append(port);
        port["index"] = 6;
        port["name"] = "analog-output-speaker";
        card.routes.append(port);
        card.activeRoutes.insert(2, QJsonObject{{"index", 5}, {"device", 2}});
        QVERIFY(card.mixerRoute(sink).isEmpty());
        auto rows = card.selectableRoutes({{75, sink}});
        QCOMPARE(rows.size(), 2);
        QCOMPARE(rows.first().toObject()["device"].toInt(), 2);
        QCOMPARE(rows.first().toObject()["node"].toInt(), 75);
        QVERIFY(rows.first().toObject()["active"].toBool());
        QVERIFY(!rows.last().toObject()["active"].toBool());
        // The shared software node can report unity while the selected
        // physical port has independent gain and mute settings.
        sink.setChannelLevels({1, 1});
        const QJsonObject props{{"channelVolumes", QJsonArray{1.5, 0.75}}, {"mute", true}};
        card.activeRoutes[2]["props"] = props;
        const auto headphones = card.mixerNode(sink);
        QCOMPARE(headphones.volume, 1.5);
        QVERIFY(headphones.muted);
        QCOMPARE(headphones.levelsAtVolume(1.0), (QVector<double>{1, 0.5}));
        sink.properties["card.profile.device"] = "0";
        QCOMPARE(card.mixerNode(sink).volume, 1.0);
        QVERIFY(!card.mixerNode(sink).muted);
        sink.setChannelLevels({0.25, 0});
        QCOMPARE(sink.levelsAtVolume(0.125), (QVector<double>{0.125, 0}));
        sink.setChannelLevels({0, 0});
        QCOMPARE(sink.levelsAtVolume(0.125), (QVector<double>{0.125, 0.125}));
        QVERIFY(card.selectableRoutes({{75, sink}}).isEmpty());
        sink.properties["card.profile.device"] = "2";
        card.properties["currentProfile"] = QJsonObject{{"index", 1}};
        QVERIFY(card.selectableRoutes({{75, sink}}).isEmpty());
    }

    void responseAndHeadroomFollowActiveChannels() {
        QTemporaryDir dir;
        StateStore store(dir.path());
        auto initial = EqState::flat(2);
        initial.headroomMode = "legacy";
        store.setState(initial);
        PipeWireGraph graph;
        ControlServer server(&store, &graph);
        const auto path = dir.filePath("control.sock");
        QVERIFY(server.listen(path));
        TestClient client;
        QVERIFY(client.connectTo(path));

        // This narrow peak falls between two points on the display curve.
        const QJsonObject edit{{"index", 0}, {"freq", 7349}, {"gain", 6}, {"q", 20}, {"channel", 0}};
        QVERIFY(client.request("eq.setBand", edit)["ok"].toBool());
        QCOMPARE(server.state().bands[0].frequencyHz, 7349.0);
        QCOMPARE(server.state().bands[0].gainDb, 6.0);
        QCOMPARE(server.state().effectivePreampDb(), -6.0);
        QVERIFY(client.request("eq.undo")["ok"].toBool());
        QCOMPARE(server.state().bands[0].frequencyHz, initial.bands[0].frequencyHz);
        QCOMPARE(server.state().bands[0].gainDb, 0.0);
        QVERIFY(client.request("eq.redo")["ok"].toBool());
        const int revision = server.revision();
        QVERIFY(!client.request("eq.setBand", {{"index", 0}, {"freq", 500}, {"gain", "bad"}})["ok"].toBool());
        QVERIFY(!client.request("eq.setBand", {{"index", 0}, {"channel", 0.5}})["ok"].toBool());
        QCOMPARE(server.revision(), revision);
        QCOMPARE(server.state().bands[0].frequencyHz, 7349.0);

        auto right = edit;
        right["index"] = 1;
        right["channel"] = 1;
        QVERIFY(client.request("eq.setBand", right)["ok"].toBool());
        QVERIFY(std::abs(server.state().combinedHeadroomDb - 6.0) < 0.001);
        QCOMPARE(server.state().effectivePreampDb(), -6.0);
        right["channel"] = 0;
        QVERIFY(client.request("eq.setBand", right)["ok"].toBool());
        QCOMPARE(server.state().effectivePreampDb(), -12.0);

        const auto reply = client.request("effects.setEnabled", {{"id", "eq"}, {"enabled", false}});
        QVERIFY(reply["ok"].toBool());
        QCOMPARE(server.state().effectivePreampDb(), 0.0);
        const auto state = reply["state"].toObject();
        QCOMPARE(state["channelPositions"].toArray(), (QJsonArray{"FL", "FR"}));
        const auto response = state["responseDb"].toArray();
        QCOMPARE(response.size(), 97);
        for (const auto db : response)
            QCOMPARE(db.toDouble(), 0.0);
    }

    void modeIsSharedAndIndependentOfAudioHistory() {
        QTemporaryDir dir;
        StateStore store(dir.path());
        auto initial = EqState::flat();
        initial.routing["targetSink"] = "speakers";
        const QJsonArray profiles{QJsonObject{{"contains", "player"}, {"preset", "Rock"}, {"enabled", true}}};
        initial.routing["autoProfiles"] = profiles;
        initial.settings["quantum"] = 256;
        store.setState(initial);
        PipeWireGraph graph;
        ControlServer server(&store, &graph);
        const auto path = dir.filePath("control.sock");
        QVERIFY(server.listen(path));
        TestClient widget, window;
        QVERIFY(widget.connectTo(path));
        QVERIFY(window.connectTo(path));
        QCOMPARE(server.state().settings["mode"].toString(), "normal");
        QCOMPARE(widget.request("state.get")["state"].toObject()["routing"].toObject()["autoProfiles"].toArray(),
                 profiles);
        QVERIFY(widget.request("eq.setBand", {{"index", 2}, {"gain", 4}})["ok"].toBool());
        QCOMPARE(window.read()["event"].toString(), "state.changed");
        const auto before = server.state().toJson();
        const int revision = server.revision();
        QVERIFY(!window.request("settings.setMode", {{"mode", "other"}})["ok"].toBool());
        QCOMPARE(server.revision(), revision);
        QVERIFY(window.request("settings.setMode", {{"mode", "advanced"}})["ok"].toBool());
        const auto notification = widget.read();
        QCOMPARE(notification["event"].toString(), "state.changed");
        QCOMPARE(notification["state"].toObject()["settings"].toObject()["mode"].toString(),
                 "advanced");
        auto after = server.state().toJson();
        after["settings"] = before["settings"];
        QCOMPARE(after, before);
        QVERIFY(widget.request("eq.undo")["ok"].toBool());
        QCOMPARE(server.state().bands.at(2).gainDb, 0.0);
        QCOMPARE(server.state().settings["mode"].toString(), "advanced");
        QVERIFY(widget.request("eq.redo")["ok"].toBool());
        QCOMPARE(server.state().bands.at(2).gainDb, 4.0);
        QVERIFY(widget.request("snapshots.save", {{"name", "test"}})["ok"].toBool());
        QVERIFY(widget.request("eq.reset")["ok"].toBool());
        QVERIFY(server.state().snapshots.contains("test"));
        QCOMPARE(server.state().routing, initial.routing);
        QCOMPARE(server.state().settings["quantum"].toInt(), 256);
        server.flush();
        StateStore reloaded(dir.path());
        QVERIFY(reloaded.load());
        QCOMPARE(reloaded.state().settings["mode"].toString(), "advanced");
        QVERIFY(widget.request("settings.setMode", {{"mode", "normal"}})["ok"].toBool());
        QVERIFY(widget.request("snapshots.recall", {{"name", "test"}})["ok"].toBool());
        QCOMPARE(server.state().settings["mode"].toString(), "normal");
        QCOMPARE(server.state().bands.at(2).gainDb, 4.0);
    }

    void servesStateAndValidatesMutations() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString config = dir.filePath(QStringLiteral("config"));
        const QString socketPath = dir.filePath(QStringLiteral("control.sock"));

        StateStore store(config);
        EqState state = EqState::safeInitial();
        store.setState(state);
        QString error;
        QVERIFY2(store.save(&error), qPrintable(error));

        PipeWireGraph graph;
        ControlServer server(&store, &graph);
        QVERIFY2(server.listen(socketPath, &error), qPrintable(error));
        TestClient client;
        QVERIFY(client.connectTo(socketPath));

        QJsonObject response = client.request(QStringLiteral("get"));
        QCOMPARE(response.value(QStringLiteral("ok")).toBool(), true);
        QCOMPARE(response.value(QStringLiteral("state")).toObject()
                     .value(QStringLiteral("preset")).toString(),
                 QString("Custom"));
        QCOMPARE(response.value(QStringLiteral("state")).toObject()
                     .value(QStringLiteral("bands")).toArray().size(),
                 10);

        response = client.request(QStringLiteral("set-band"),
                                  {{QStringLiteral("index"), 2},
                                   {QStringLiteral("gain"), 1.0}});
        QCOMPARE(response.value(QStringLiteral("ok")).toBool(), true);
        QCOMPARE(response.value(QStringLiteral("state")).toObject()
                     .value(QStringLiteral("bands")).toArray()[2]
                     .toObject().value(QStringLiteral("gain")).toDouble(),
                 1.0);

        response = client.request(QStringLiteral("set-q"),
                                  {{QStringLiteral("index"), 2},
                                   {QStringLiteral("q"), 0.0}});
        QCOMPARE(response.value(QStringLiteral("ok")).toBool(), false);
        QVERIFY(!response.value(QStringLiteral("error")).toString().isEmpty());

        response = client.request(QStringLiteral("set-preset"),
                                  {{QStringLiteral("name"), QStringLiteral("Rock")}});
        QCOMPARE(response.value(QStringLiteral("ok")).toBool(), true);
        QCOMPARE(response.value(QStringLiteral("state")).toObject()
                     .value(QStringLiteral("bands")).toArray()[2]
                     .toObject().value(QStringLiteral("gain")).toDouble(),
                 -1.5);

        QCOMPARE(client.request(QStringLiteral("store"),
                                {{QStringLiteral("slot"), QStringLiteral("1")}})
                     .value(QStringLiteral("ok")).toBool(),
                 true);
        response = client.request(QStringLiteral("recall"),
                                  {{QStringLiteral("slot"), QStringLiteral("1")}});
        QCOMPARE(response.value(QStringLiteral("ok")).toBool(), true);

        QTest::qWait(400);
        StateStore loaded(config);
        QVERIFY2(loaded.load(&error), qPrintable(error));
        QCOMPARE(loaded.state().comparisonSlots.size(), 1);
        QCOMPARE(loaded.state().preset, QString("Custom"));
    }


    void dynamicBandsEffectsAndHistory() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString socketPath = dir.filePath(QStringLiteral("control.sock"));
        StateStore store(dir.filePath(QStringLiteral("config")));
        store.setState(EqState::flat());
        PipeWireGraph graph;
        ControlServer server(&store, &graph);
        QString error;
        QVERIFY2(server.listen(socketPath, &error), qPrintable(error));
        TestClient client;
        QVERIFY(client.connectTo(socketPath));

        QJsonObject response = client.request(QStringLiteral("eq.setLayout"),
                                              {{QStringLiteral("count"), 31}});
        QCOMPARE(response.value(QStringLiteral("ok")).toBool(), true);
        QCOMPARE(response.value(QStringLiteral("state")).toObject()
                     .value(QStringLiteral("bands")).toArray().size(), 31);

        response = client.request(QStringLiteral("eq.addBand"),
                                  {{QStringLiteral("freq"), 1234},
                                   {QStringLiteral("gain"), 3.5},
                                   {QStringLiteral("type"), QStringLiteral("lowShelf")},
                                   {QStringLiteral("channel"), 1}});
        QCOMPARE(response.value(QStringLiteral("ok")).toBool(), true);
        QJsonArray bands = response.value(QStringLiteral("state")).toObject()
                               .value(QStringLiteral("bands")).toArray();
        QCOMPARE(bands.size(), 32);
        QCOMPARE(bands.last().toObject().value(QStringLiteral("channel")).toInt(), 1);

        response = client.request(QStringLiteral("effects.add"),
                                  {{QStringLiteral("type"), QStringLiteral("limiter")}});
        QCOMPARE(response.value(QStringLiteral("ok")).toBool(), true);
        response = client.request(QStringLiteral("effects.setParams"),
                                  {{QStringLiteral("id"), QStringLiteral("limiter")},
                                   {QStringLiteral("params"),
                                    QJsonObject{{QStringLiteral("ceilingDb"), -3.0}}}});
        QCOMPARE(response.value(QStringLiteral("ok")).toBool(), true);
        response = client.request(QStringLiteral("effects.add"),
                                  {{QStringLiteral("type"), QStringLiteral("stereo")}});
        QCOMPARE(response.value(QStringLiteral("ok")).toBool(), true);
        response = client.request(QStringLiteral("effects.move"),
                                  {{QStringLiteral("id"), QStringLiteral("stereo")},
                                   {QStringLiteral("index"), 0}});
        QCOMPARE(response.value(QStringLiteral("ok")).toBool(), true);
        const QJsonArray effects = response.value(QStringLiteral("state")).toObject()
                                       .value(QStringLiteral("effects")).toArray();
        QCOMPARE(effects.first().toObject().value(QStringLiteral("type")).toString(),
                 QStringLiteral("stereo"));

        response = client.request(QStringLiteral("eq.setHeadroomMode"),
                                  {{QStringLiteral("mode"), QStringLiteral("combined")}});
        QCOMPARE(response.value(QStringLiteral("ok")).toBool(), true);
        const QJsonObject state = response.value(QStringLiteral("state")).toObject();
        QVERIFY(state.value(QStringLiteral("combinedHeadroomDb")).toDouble() >= 0.0);

        response = client.request(QStringLiteral("snapshots.save"),
                                  {{QStringLiteral("name"), QStringLiteral("Before undo")}});
        QCOMPARE(response.value(QStringLiteral("ok")).toBool(), true);

        response = client.request(QStringLiteral("eq.undo"));
        QCOMPARE(response.value(QStringLiteral("ok")).toBool(), true);
        QVERIFY(!response.value(QStringLiteral("state")).toObject()
                     .value(QStringLiteral("snapshots")).toObject().contains(QStringLiteral("Before undo")));
        response = client.request(QStringLiteral("eq.redo"));
        QCOMPARE(response.value(QStringLiteral("ok")).toBool(), true);
        QCOMPARE(response.value(QStringLiteral("state")).toObject()
                     .value(QStringLiteral("bands")).toArray().size(), 32);
        QVERIFY(response.value(QStringLiteral("state")).toObject()
                    .value(QStringLiteral("snapshots")).toObject().contains(QStringLiteral("Before undo")));

        response = client.request(QStringLiteral("effects.remove"),
                                  {{QStringLiteral("id"), QStringLiteral("limiter")}});
        QCOMPARE(response.value(QStringLiteral("ok")).toBool(), true);
        QCOMPARE(response.value(QStringLiteral("state")).toObject()
                     .value(QStringLiteral("effects")).toArray().size(), 2);
        response = client.request(QStringLiteral("effects.remove"),
                                  {{QStringLiteral("id"), QStringLiteral("eq")}});
        QCOMPARE(response.value(QStringLiteral("ok")).toBool(), false);

        response = client.request(QStringLiteral("effects.add"),
                                  {{QStringLiteral("type"), QStringLiteral("compressor")}});
        QCOMPARE(response.value(QStringLiteral("ok")).toBool(), true);
        response = client.request(QStringLiteral("effects.setParam"),
                                  {{QStringLiteral("id"), QStringLiteral("compressor")},
                                   {QStringLiteral("key"), QStringLiteral("attackMs")},
                                   {QStringLiteral("value"), -1}});
        QCOMPARE(response.value(QStringLiteral("ok")).toBool(), false);
        response = client.request(QStringLiteral("effects.setParam"),
                                  {{QStringLiteral("id"), QStringLiteral("compressor")},
                                   {QStringLiteral("key"), QStringLiteral("ratio")},
                                   {QStringLiteral("value"), 0}});
        QCOMPARE(response.value(QStringLiteral("ok")).toBool(), false);
        response = client.request(QStringLiteral("effects.setParam"),
                                  {{QStringLiteral("id"), QStringLiteral("compressor")},
                                   {QStringLiteral("key"), QStringLiteral("unknown")},
                                   {QStringLiteral("value"), 1}});
        QCOMPARE(response.value(QStringLiteral("ok")).toBool(), false);
        response = client.request(QStringLiteral("effects.setParams"),
                                  {{QStringLiteral("id"), QStringLiteral("compressor")},
                                   {QStringLiteral("params"),
                                    QJsonObject{{QStringLiteral("attackMs"), 2.0},
                                                {QStringLiteral("ratio"), -1.0}}}});
        QCOMPARE(response.value(QStringLiteral("ok")).toBool(), false);
        response = client.request(QStringLiteral("effects.remove"),
                                  {{QStringLiteral("id"), QStringLiteral("compressor")}});
        QCOMPARE(response.value(QStringLiteral("ok")).toBool(), true);

        response = client.request(QStringLiteral("eq.setBand"),
                                  {{QStringLiteral("index"), 0},
                                   {QStringLiteral("field"), QStringLiteral("type")},
                                   {QStringLiteral("value"), QStringLiteral("allPass")}});
        QCOMPARE(response.value(QStringLiteral("ok")).toBool(), true);
        response = client.request(QStringLiteral("eq.setBand"),
                                  {{QStringLiteral("index"), 0},
                                   {QStringLiteral("field"), QStringLiteral("channel")},
                                   {QStringLiteral("value"), 1}});
        QCOMPARE(response.value(QStringLiteral("ok")).toBool(), true);
        response = client.request(QStringLiteral("eq.removeBand"),
                                  {{QStringLiteral("index"), 0}});
        QCOMPARE(response.value(QStringLiteral("ok")).toBool(), true);
    }

    void peaceImportSkipsRepeatedNeutralBanks() {
        QTemporaryDir dir;
        StateStore store(dir.path());
        store.setState(EqState::flat());
        PipeWireGraph graph;
        ControlServer server(&store, &graph);
        const auto path = dir.filePath("control.sock");
        QVERIFY(server.listen(path));
        TestClient client;
        QVERIFY(client.connectTo(path));

        const QDir fixtures(QFINDTESTDATA("../../compat/tests/data"));
        for (const int count : {13, 31}) {
            const auto file = fixtures.filePath(count == 13 ? "rock-13.peace" : "one-third-octave-31.peace");
            const auto result = client.request("import.file", {{"path", file}});
            QVERIFY2(result["ok"].toBool(), qPrintable(result["error"].toString()));
            QCOMPARE(server.state().bands.size(), count);
            QCOMPARE(result["import"].toObject()["neutralSpeakerBanks"].toInt(), 8);
        }
        // The graphic flag changes how the master is represented in Peace.
        // Its secondary representation must not add another copy to the EQ.
        auto result = client.request("import.text", {{"name", "graphic.peace"},
            {"text", "[General]\nGraphicEQ=1\n[Frequencies]\nFrequency1=1000\nFrequency2=2000\n"
                     "[Gains]\nGain1=3\nGain2=4\n"}});
        QVERIFY2(result["ok"].toBool(), qPrintable(result["error"].toString()));
        QCOMPARE(server.state().bands.size(), 2);
        QCOMPARE(server.state().bands[1].gainDb, 4.0);
        result = client.request("import.file", {{"path", fixtures.filePath("peace-channels.peace")}});
        QVERIFY2(result["ok"].toBool(), qPrintable(result["error"].toString()));
        const auto &bands = server.state().bands;
        QCOMPARE(bands.size(), 6);
        QCOMPARE(bands[2].channel, 0);
        QCOMPARE(bands[2].gainDb, 16.5);
        QCOMPARE(bands[5].channel, 1);
        QCOMPARE(bands[5].gainDb, -14.5);
        QCOMPARE(result["import"].toObject()["unsupported"].toArray().size(), 2);
    }

    void channelSelectionsSurviveImportAndExport() {
        QTemporaryDir dir;
        StateStore store(dir.path());
        auto initial = EqState::flat();
        initial.headroomMode = "legacy";
        store.setState(initial);
        PipeWireGraph graph;
        ControlServer server(&store, &graph);
        const auto path = dir.filePath("control.sock");
        QVERIFY(server.listen(path));
        TestClient client;
        QVERIFY(client.connectTo(path));

        const auto load = [&](const QString &text) {
            return client.request("import.text", {{"text", text}, {"name", "channels.txt"}});
        };
        auto result = load("Channel: R\nFilter 1: ON PK Fc 1000 Hz Gain 5 dB Q 1.4\n"
                           "Channel: RL RR\nFilter 2: ON PK Fc 250 Hz Gain 8 dB Q 1.4\n"
                           "Channel: all\nFilter 3: ON PK Fc 500 Hz Gain 0 dB Q 1.4\n");
        QVERIFY2(result["ok"].toBool(), qPrintable(result["error"].toString()));
        auto speakers = [&]() {
            QList<int> indices;
            for (const auto &band : server.state().bands)
                indices.append(band.channel);
            return indices;
        };
        QCOMPARE(speakers(), (QList<int>{1, 4, 5, -1}));
        // Inactive rear speakers must not turn down the stereo output.
        QCOMPARE(server.state().effectivePreampDb(), -5.0);
        result = client.request("export.apo");
        QVERIFY(result["ok"].toBool());
        const auto apo = result["text"].toString();
        QVERIFY(apo.contains("Channel: R\n"));
        QVERIFY(apo.contains("Channel: RR\n"));
        QVERIFY(load(apo)["ok"].toBool());
        QCOMPARE(speakers(), (QList<int>{-1, 1, 4, 5}));
        QVERIFY(!load("Channel: unknown\nFilter 1: ON PK Fc 100 Hz Gain 12 dB Q 1\n")["ok"].toBool());
        QCOMPARE(speakers(), (QList<int>{-1, 1, 4, 5}));
        QVERIFY(load("Channel: L\nGraphicEQ: 100 1; 250 0; 1000 -3\n")["ok"].toBool());
        QCOMPARE(speakers(), (QList<int>{0, 0, 0}));
    }

    void exportsAndImportsPreserveDiagnostics() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString socketPath = dir.filePath(QStringLiteral("control.sock"));
        StateStore store(dir.filePath(QStringLiteral("config")));
        store.setState(EqState::flat());
        PipeWireGraph graph;
        ControlServer server(&store, &graph);
        QString error;
        QVERIFY2(server.listen(socketPath, &error), qPrintable(error));
        TestClient client;
        QVERIFY(client.connectTo(socketPath));

        const QString importPath = dir.filePath(QStringLiteral("autoeq.txt"));
        QFile file(importPath);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("Preamp: -5.0 dB\nFilter 1: ON PK Fc 100 Hz Gain 2.0 dB Q 1.4\n"
                   "Filter 2: ON LSC Fc 10000 Hz Gain -1.5 dB Q 0.7\n");
        file.close();
        QJsonObject response = client.request(QStringLiteral("import.file"),
                                              {{QStringLiteral("path"), importPath}});
        QCOMPARE(response.value(QStringLiteral("ok")).toBool(), true);
        QCOMPARE(response.value(QStringLiteral("state")).toObject()
                     .value(QStringLiteral("bands")).toArray().size(), 2);
        QCOMPARE(response.value(QStringLiteral("state")).toObject()
                     .value(QStringLiteral("bands")).toArray()[1]
                     .toObject().value(QStringLiteral("type")).toString(),
                 QStringLiteral("lowShelf"));
        QVERIFY(response.value(QStringLiteral("import")).toObject().contains(QStringLiteral("unsupported")));

        const QString exportPath = dir.filePath(QStringLiteral("exported.txt"));
        response = client.request(QStringLiteral("export.apo"),
                                  {{QStringLiteral("path"), exportPath}});
        QCOMPARE(response.value(QStringLiteral("ok")).toBool(), true);
        QVERIFY(QFileInfo::exists(exportPath));
        QFile exported(exportPath);
        QVERIFY(exported.open(QIODevice::ReadOnly));
        const QString text = QString::fromUtf8(exported.readAll());
        QVERIFY(text.contains(QStringLiteral("Preamp:")));
        QVERIFY(text.contains(QStringLiteral("Fc 100")));

        response = client.request(QStringLiteral("import.file"),
                                  {{QStringLiteral("path"), exportPath}});
        QCOMPARE(response.value(QStringLiteral("ok")).toBool(), true);
        QCOMPARE(response.value(QStringLiteral("state")).toObject()
                     .value(QStringLiteral("bands")).toArray().size(), 2);
        QCOMPARE(response.value(QStringLiteral("state")).toObject()
                     .value(QStringLiteral("bands")).toArray()[0]
                     .toObject().value(QStringLiteral("type")).toString(),
                 QStringLiteral("peak"));
    }
    void refusesASecondServerOnTheSameSocket() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString socketPath = dir.filePath(QStringLiteral("control.sock"));
        StateStore store(dir.filePath(QStringLiteral("config")));
        store.setState(EqState::flat());
        PipeWireGraph firstGraph;
        PipeWireGraph secondGraph;
        ControlServer first(&store, &firstGraph);
        ControlServer second(&store, &secondGraph);
        QString error;
        QVERIFY2(first.listen(socketPath, &error), qPrintable(error));
        QVERIFY(!second.listen(socketPath, &error));
        QVERIFY(error.contains(QStringLiteral("already running")));
    }

    void preampRunsBeforeLimiterAndBypassClearsLatency() {
        DspEngine engine(2, QStringLiteral("peacepipe.dsp.unit"));
        engine.setSampleRate(48000);

        EqState state = EqState::flat();
        state.enabled = true;
        state.preventClipping = false;  // Exercise deliberate gain before any attenuation.
        state.preampDb = 12.0;
        Effect limiter;
        limiter.id = QStringLiteral("limiter");
        limiter.type = QStringLiteral("limiter");
        limiter.enabled = true;
        limiter.params = QJsonObject{{QStringLiteral("ceilingDb"), -6.0},
                                     {QStringLiteral("attackMs"), 0.1},
                                     {QStringLiteral("releaseMs"), 50.0},
                                     {QStringLiteral("lookaheadMs"), 5.0}};
        state.effects = {limiter};
        engine.setEqState(state);
        QCOMPARE(engine.latencyFrames(), 240);

        std::vector<float> left(2048, 0.5F);
        std::vector<float> right(2048, 0.5F);
        float *buffers[2] = {left.data(), right.data()};
        engine.processBlockForBenchmark(buffers, 2, 2048);
        const double ceiling = std::pow(10.0, -6.0 / 20.0);
        float maxPeak = 0.0F;
        for (std::size_t i = 512; i < left.size(); ++i)
            maxPeak = std::max(maxPeak, std::fabs(left[i]));
        QVERIFY2(maxPeak <= ceiling + 0.01, qPrintable(QString::number(maxPeak)));

        state.enabled = false;
        engine.setEqState(state);
        QCOMPARE(engine.latencyFrames(), 0);
    }
};

QTEST_MAIN(DaemonTests)
#include "daemon_tests.moc"
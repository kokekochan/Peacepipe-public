#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QtTest>

#include "peacepipe/models.h"
#include "peacepipe/state_store.h"

using namespace peacepipe;

class CoreTests : public QObject {
    Q_OBJECT

private slots:
    void flatAndSafeInitialAreDistinct() {
        const EqState flat = EqState::flat();
        QCOMPARE(flat.bands.size(), 10);
        QCOMPARE(flat.preampDb, 0.0);
        QCOMPARE(flat.preset, QString("Flat"));
        for (const EqBand &band : flat.bands)
            QCOMPARE(band.gainDb, 0.0);

        const EqState safe = EqState::safeInitial();
        QCOMPARE(safe.preampDb, -4.5);
        QVERIFY(safe.preventClipping);
        QCOMPARE(safe.bands[3].gainDb, -4.5);
    }

    void recoveryKeepsBothInvalidFilesAndRestoresGoodEdits() {
        QTemporaryDir dir;
        const QString path = dir.filePath("state.json");
        auto corrupt = [](const QString &filePath) {
            QFile file(filePath);
            return file.open(QIODevice::WriteOnly) && file.write("{broken") == 7;
        };
        QVERIFY(corrupt(path));
        StateStore service(dir.path());
        QVERIFY(!service.load());
        service.useRecoveryFile();
        QCOMPARE(service.state().preset, "Flat");
        QVERIFY(service.inRecovery());
        QVERIFY(service.canSave());
        auto edited = service.state();
        edited.bands[0].gainDb = 2.5;
        service.setState(edited);
        QVERIFY(service.save());
        StateStore restart(dir.path());
        QVERIFY(!restart.load());
        restart.useRecoveryFile();
        QCOMPARE(restart.state().bands.at(0).gainDb, 2.5);
        QVERIFY(corrupt(service.filePath()));
        StateStore temporary(dir.path());
        QVERIFY(!temporary.load());
        temporary.useRecoveryFile();
        QCOMPARE(temporary.state().preset, "Flat");
        QVERIFY(!temporary.save());
        for (const auto &name : {path, service.filePath()}) {
            QFile file(name);
            QVERIFY(file.open(QIODevice::ReadOnly));
            QCOMPARE(file.readAll(), QByteArray("{broken"));
        }
    }

    void effectivePreampUsesLargestBoost() {
        EqState state = EqState::flat();
        state.headroomMode = "legacy";
        state.preampDb = -1.0;
        state.bands[0].gainDb = 6.0;
        state.bands[1].gainDb = 3.0;
        state.preventClipping = true;
        QCOMPARE(state.effectivePreampDb(), -6.0);
        state.ensureEqEffect();
        state.effects[0].enabled = false;
        QCOMPARE(state.effectivePreampDb(), -1.0);
        state.effects[0].enabled = true;
        state.bands[0].gainDb = 0.0;
        state.bands[1].gainDb = 0.0;
        QCOMPARE(state.effectivePreampDb(), -1.0);
    }

    void antiClipUsesExistingHeadroom() {
        auto state = EqState::flat();
        QVERIFY(state.preventClipping);
        QCOMPARE(state.headroomMode, "combined");
        state.preampDb = -4.5;
        state.combinedHeadroomDb = 5.32;
        QCOMPARE(state.effectivePreampDb(), -5.4);
        state.preampDb = -8.0;
        QCOMPARE(state.effectivePreampDb(), -8.0);
        state.preampDb = 4.0;
        QCOMPARE(state.effectivePreampDb(), -5.4);
        state.headroomMode = "legacy";
        QCOMPARE(state.effectivePreampDb(), -5.4);
        state.preventClipping = false;
        QCOMPARE(state.effectivePreampDb(), 4.0);
    }

    void jsonRoundTripPreservesUnknownFields() {
        EqState state = EqState::safeInitial();
        state.extra.insert(QStringLiteral("futureField"), QStringLiteral("keep me"));
        state.bands[0].extra.insert(QStringLiteral("bandFuture"), 42);
        state.customPresets.insert(QStringLiteral("Mine"),
                                   QJsonObject{{QStringLiteral("preamp"), -2.0}});
        const QJsonObject json = state.toJson();
        QCOMPARE(json.value(QStringLiteral("futureField")).toString(), QString("keep me"));
        QCOMPARE(json.value(QStringLiteral("schemaVersion")).toInt(), kStateSchemaVersion);

        ValidationResult validation;
        const EqState restored = EqState::fromJson(json, &validation);
        QVERIFY2(validation.ok, qPrintable(validation.errors.join('\n')));
        QCOMPARE(restored.extra.value(QStringLiteral("futureField")).toString(), QString("keep me"));
        QCOMPARE(restored.bands[0].extra.value(QStringLiteral("bandFuture")).toInt(), 42);
        QCOMPARE(restored.bands[0].gainDb, state.bands[0].gainDb);
        QVERIFY(restored.customPresets.contains(QStringLiteral("Mine")));
    }

    void stateStoreWritesPrivateAtomicFiles() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        StateStore store(dir.filePath(QStringLiteral("peacepipe")));
        EqState state = EqState::safeInitial();
        store.setState(state);
        QString error;
        QVERIFY2(store.save(&error), qPrintable(error));

        const QFileInfo info(store.filePath());
        QVERIFY(info.exists());
        QVERIFY(info.permissions() & QFileDevice::ReadOwner);
        QVERIFY(info.permissions() & QFileDevice::WriteOwner);
        QVERIFY(!(info.permissions() & QFileDevice::ReadGroup));
        QVERIFY(!(info.permissions() & QFileDevice::ReadOther));

        StateStore loaded(dir.filePath(QStringLiteral("peacepipe")));
        QVERIFY2(loaded.load(&error), qPrintable(error));
        QCOMPARE(loaded.state().bands.size(), 10);
        QCOMPARE(loaded.state().preampDb, -4.5);
        QCOMPARE(loaded.state().preset, QString("Custom"));
    }

    void migrationBacksUpAndWritesNewState() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString legacyDir = dir.filePath(QStringLiteral("legacy"));
        const QString targetDir = dir.filePath(QStringLiteral("peacepipe"));
        QVERIFY(QDir().mkpath(legacyDir));

        EqState legacyState = EqState::safeInitial();
        legacyState.bands[2].gainDb = 1.25;
        QFile legacyFile(QDir(legacyDir).filePath(QStringLiteral("state.json")));
        QVERIFY(legacyFile.open(QIODevice::WriteOnly));
        legacyFile.write(QJsonDocument(legacyState.toJson()).toJson());
        legacyFile.close();
        QVERIFY(QFile(QDir(legacyDir).filePath(QStringLiteral("active.txt"))).open(QIODevice::WriteOnly));
        QFile active(QDir(legacyDir).filePath(QStringLiteral("active.txt")));
        QVERIFY(active.open(QIODevice::WriteOnly));
        active.write("Device: all\n");
        active.close();
        QFile config(QDir(legacyDir).filePath(QStringLiteral("config.txt")));
        QVERIFY(config.open(QIODevice::WriteOnly));
        config.write("Include: active.txt\n");
        config.close();

        StateStore dry(targetDir, legacyDir);
        QString error;
        QVERIFY2(dry.migrateLegacy(true, &error), qPrintable(error));
        QVERIFY(!QFileInfo::exists(stateFilePath(targetDir)));
        QVERIFY(!QFileInfo::exists(QDir(targetDir).filePath(QStringLiteral("backups"))));

        StateStore migrated(targetDir, legacyDir);
        QString backup;
        QVERIFY2(migrated.migrateLegacy(false, &error, &backup), qPrintable(error));
        QVERIFY(QFileInfo::exists(stateFilePath(targetDir)));
        QVERIFY(QFileInfo::exists(QDir(backup).filePath(QStringLiteral("manifest.json"))));
        QVERIFY(QFileInfo::exists(QDir(backup).filePath(QStringLiteral("active.txt"))));
        QVERIFY(QFileInfo::exists(QDir(backup).filePath(QStringLiteral("config.txt"))));
        QCOMPARE(migrated.state().bands[2].gainDb, 1.25);
        QCOMPARE(migrated.state().schemaVersion, kStateSchemaVersion);
    }


    void malformedEffectsCannotOverflowEngineOrder() {
        QJsonObject object = EqState::flat().toJson();
        QJsonArray effects;
        for (int i = 0; i < 18; ++i) {
            effects.append(QJsonObject{{QStringLiteral("id"), QStringLiteral("eq-%1").arg(i)},
                                       {QStringLiteral("type"), QStringLiteral("eq")},
                                       {QStringLiteral("enabled"), true},
                                       {QStringLiteral("params"), QJsonObject{}}});
        }
        object.insert(QStringLiteral("effects"), effects);
        ValidationResult validation;
        const EqState state = EqState::fromJson(object, &validation);
        QVERIFY(!validation.ok);
        QVERIFY(validation.errors.join(' ').contains(QStringLiteral("EQ stage")));
    }

    void oversizedStateIsRejectedBeforeSaving() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        StateStore store(dir.filePath(QStringLiteral("peacepipe")));
        EqState state = EqState::flat();
        state.extra.insert(QStringLiteral("large"), QString(5 * 1024 * 1024, QChar('x')));
        store.setState(state);
        QString error;
        QVERIFY(!store.save(&error));
        QVERIFY(!error.isEmpty());
        QVERIFY(!QFileInfo::exists(store.filePath()));
    }
    void invalidStateFailsWithoutSaving() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        StateStore store(dir.filePath(QStringLiteral("peacepipe")));
        QVERIFY(QDir().mkpath(store.configDirectory()));
        QFile file(store.filePath());
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(R"({"bands": [1,2,3]})");
        file.close();
        const QByteArray before = QJsonDocument(QJsonObject{{QStringLiteral("bands"),
                                                             QJsonArray{1, 2, 3}}})
                                      .toJson();
        QString error;
        QVERIFY(!store.load(&error));
        QVERIFY(!error.isEmpty());
        QFile check(store.filePath());
        QVERIFY(check.open(QIODevice::ReadOnly));
        QVERIFY(check.readAll().contains("1,2,3") || check.readAll().contains("1, 2, 3"));
        QVERIFY(!before.isEmpty());
    }

    void freshConfigDirectoryIsCreatedOnSave() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString nested = dir.filePath(QStringLiteral("one/two/peacepipe"));
        StateStore store(nested);
        store.setState(EqState::flat());
        QString error;
        QVERIFY2(store.save(&error), qPrintable(error));
        QVERIFY(QFileInfo::exists(store.filePath()));
    }
};

QTEST_MAIN(CoreTests)
#include "core_tests.moc"
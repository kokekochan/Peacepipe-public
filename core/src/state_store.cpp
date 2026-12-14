#include "peacepipe/state_store.h"

#include <QDateTime>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QLockFile>
#include <QSaveFile>

namespace peacepipe {
namespace {
constexpr qint64 kMaximumStateBytes = 4 * 1024 * 1024;

bool readJsonFile(const QString &path, QJsonObject *object, QString *error) {
    QFile file(path);
    if (!file.exists()) {
        if (error)
            *error = QStringLiteral("state file does not exist");
        return false;
    }
    if (!file.open(QIODevice::ReadOnly))
        return false;
    if (file.size() > kMaximumStateBytes) {
        if (error)
            *error = QStringLiteral("state file is too large");
        return false;
    }
    QJsonParseError parseError{};
    const QJsonDocument document = QJsonDocument::fromJson(file.readAll(), &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
        if (error)
            *error = QStringLiteral("invalid JSON: %1").arg(parseError.errorString());
        return false;
    }
    *object = document.object();
    return true;
}
} // namespace

StateStore::StateStore(QString configDirectory, QString legacyDirectory)
    : m_configDirectory(configDirectory.isEmpty() ? defaultConfigDirectory() : std::move(configDirectory)),
      m_filePath(stateFilePath(m_configDirectory)),
      m_legacyDirectory(std::move(legacyDirectory)) {}

bool StateStore::load(QString *error) {
    QJsonObject object;
    if (!readJsonFile(m_filePath, &object, error))
        return false;
    ValidationResult validation;
    EqState loaded = EqState::fromJson(object, &validation);
    if (!validation.ok) {
        if (error)
            *error = validation.errors.join(QStringLiteral("; "));
        return false;
    }
    m_state = std::move(loaded);
    m_hasState = true;
    return true;
}

void StateStore::useRecoveryFile() {
    m_recovery = true;
    m_filePath = QDir(m_configDirectory).filePath(QStringLiteral("state.recovery.json"));
    m_canSave = !QFileInfo::exists(m_filePath) || load();
    if (!m_hasState || !m_canSave)
        setState(EqState::flat());
}

bool StateStore::loadLegacy(QString *error) {
    QJsonObject object;
    if (!readJsonFile(m_legacyDirectory.isEmpty() ? legacyStateFilePath()
                                                 : QDir(m_legacyDirectory).filePath(QStringLiteral("state.json")),
                      &object, error))
        return false;
    ValidationResult validation;
    EqState loaded = EqState::fromJson(object, &validation);
    if (!validation.ok || loaded.bands.size() != kLegacyBandCount) {
        if (error)
            *error = validation.errors.isEmpty() ? QStringLiteral("legacy state must contain ten bands")
                                                 : validation.errors.join(QStringLiteral("; "));
        return false;
    }
    m_state = std::move(loaded);
    m_state.schemaVersion = kStateSchemaVersion;
    m_hasState = true;
    return true;
}

bool StateStore::save(QString *error) const {
    if (!m_canSave) {
        if (error)
            *error = QStringLiteral("Both state files need repair. Changes are temporary.");
        return false;
    }
    const ValidationResult validation = m_state.validate();
    if (!validation.ok) {
        if (error)
            *error = validation.errors.join(QStringLiteral("; "));
        return false;
    }
    const QByteArray json = QJsonDocument(m_state.toJson()).toJson(QJsonDocument::Indented);
    if (json.size() > kMaximumStateBytes) {
        if (error)
            *error = QStringLiteral("serialized state exceeds the 4 MiB limit");
        return false;
    }
    QDir directory(m_configDirectory);
    if (!directory.mkpath(QStringLiteral("."))) {
        if (error)
            *error = QStringLiteral("cannot create config directory");
        return false;
    }

    QLockFile lock(m_filePath + QStringLiteral(".lock"));
    lock.setStaleLockTime(5000);
    if (!lock.tryLock(1000)) {
        if (error)
            *error = QStringLiteral("state is locked by another process");
        return false;
    }

    QSaveFile file(m_filePath);
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly)) {
        if (error)
            *error = file.errorString();
        return false;
    }
    if (file.write(json) != json.size() || !file.commit()) {
        if (error)
            *error = file.errorString();
        return false;
    }
    QFile::setPermissions(m_filePath, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    return true;
}

bool StateStore::migrateLegacy(bool dryRun, QString *error, QString *backupPath) {
    StateStore legacy(QString(), m_legacyDirectory);
    if (!legacy.loadLegacy(error))
        return false;
    m_state = legacy.state();
    m_hasState = true;
    if (dryRun)
        return true;

    const QString stamp = QDateTime::currentDateTimeUtc().toString(QStringLiteral("yyyyMMdd-HHmmss-zzz"));
    QDir configDirectory(m_configDirectory);
    const QString backup = configDirectory.filePath(QStringLiteral("backups/legacy-") + stamp);
    if (!QDir().mkpath(backup)) {
        if (error)
            *error = QStringLiteral("cannot create migration backup");
        return false;
    }

    const QDir legacyDirectory(m_legacyDirectory.isEmpty() ? legacyConfigDirectory()
                                                        : m_legacyDirectory);
    QJsonArray files;
    const QStringList names{QStringLiteral("state.json"), QStringLiteral("active.txt"),
                            QStringLiteral("config.txt")};
    for (const QString &name : names) {
        const QString source = legacyDirectory.filePath(name);
        if (!QFileInfo::exists(source))
            continue;
        const QString destination = QDir(backup).filePath(name);
        if (!QFile::copy(source, destination)) {
            if (error)
                *error = QStringLiteral("cannot back up legacy %1").arg(name);
            return false;
        }
        QFile file(source);
        const QByteArray hash = file.open(QIODevice::ReadOnly)
                                    ? QCryptographicHash::hash(file.readAll(), QCryptographicHash::Sha256).toHex()
                                    : QByteArray();
        files.append(QJsonObject{{QStringLiteral("name"), name},
                                 {QStringLiteral("sha256"), QString::fromLatin1(hash)}});
    }
    if (QFileInfo::exists(m_filePath)) {
        const QString destination = QDir(backup).filePath(QStringLiteral("peacepipe-state-before-migration.json"));
        if (!QFile::copy(m_filePath, destination)) {
            if (error)
                *error = QStringLiteral("cannot back up existing Peacepipe state");
            return false;
        }
    }
    QSaveFile manifest(QDir(backup).filePath(QStringLiteral("manifest.json")));
    manifest.setDirectWriteFallback(false);
    if (!manifest.open(QIODevice::WriteOnly)) {
        if (error)
            *error = QStringLiteral("cannot write migration manifest");
        return false;
    }
    const QJsonObject manifestObject{
        {QStringLiteral("kind"), QStringLiteral("peacepipe-legacy-migration")},
        {QStringLiteral("created"), QDateTime::currentDateTimeUtc().toString(Qt::ISODate)},
        {QStringLiteral("source"), legacyDirectory.absolutePath()},
        {QStringLiteral("files"), files},
    };
    const QByteArray manifestJson = QJsonDocument(manifestObject).toJson(QJsonDocument::Indented);
    if (manifest.write(manifestJson) != manifestJson.size() || !manifest.commit()) {
        if (error)
            *error = QStringLiteral("cannot write migration manifest");
        return false;
    }
    if (!save(error))
        return false;
    if (backupPath)
        *backupPath = backup;
    return true;
}

} // namespace peacepipe
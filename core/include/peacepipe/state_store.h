#pragma once

#include "peacepipe/models.h"

#include <QString>

namespace peacepipe {

class StateStore {
public:
    explicit StateStore(QString configDirectory = {}, QString legacyDirectory = {});

    const QString &configDirectory() const { return m_configDirectory; }
    const QString &filePath() const { return m_filePath; }
    const EqState &state() const { return m_state; }
    bool hasState() const { return m_hasState; }

    bool load(QString *error = nullptr);
    // Native service fallback after load() rejects state.json. Never write
    // over the rejected file, including on an automatic shutdown flush.
    void useRecoveryFile();
    bool inRecovery() const { return m_recovery; }
    bool canSave() const { return m_canSave; }
    bool loadLegacy(QString *error = nullptr);
    bool save(QString *error = nullptr) const;
    bool migrateLegacy(bool dryRun, QString *error = nullptr, QString *backupPath = nullptr);

    void setState(const EqState &state) {
        m_state = state;
        m_hasState = true;
    }

private:
    QString m_configDirectory;
    QString m_filePath;
    QString m_legacyDirectory;
    EqState m_state;
    bool m_hasState = false;
    bool m_recovery = false;
    bool m_canSave = true;
};

} // namespace peacepipe
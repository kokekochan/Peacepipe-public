#pragma once

#include <QJsonObject>
#include <QProcess>
#include <QUrl>

namespace peacepipe {

// pw-record owns stream negotiation, WAV encoding and finalization. The daemon
// owns one child so a panel closing or a mode change cannot lose the Stop button.
class PlaybackRecorder : public QObject {
    Q_OBJECT

public:
    PlaybackRecorder();
    ~PlaybackRecorder() override;
    bool start(const QUrl &folder, const QString &sinkSerial, int rate, QString *error);
    void stop(const QString &reason = {});
    void checkOutput(const QString &sinkSerial);
    QJsonObject status() const;
    bool active() const { return m_process.state() != QProcess::NotRunning; }

signals:
    void changed();

private:
    QProcess m_process;
    QString m_target;
    QString m_path;
    QString m_error;
    qint64 m_startedAt = 0;
    bool m_stopping = false;
    bool m_needsFolder = false;
};

} // namespace peacepipe

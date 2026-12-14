#include "playback_recorder.h"

#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QStandardPaths>
#include <QTemporaryFile>
#include <QTimer>
#ifdef Q_OS_LINUX
#include <sys/prctl.h>
#include <signal.h>
#endif

namespace peacepipe {

PlaybackRecorder::PlaybackRecorder() {
#ifdef Q_OS_LINUX
    // Also end the recording if an unsupervised daemon crashes.
    m_process.setChildProcessModifier([] { prctl(PR_SET_PDEATHSIG, SIGTERM); });
#endif
    connect(&m_process, &QProcess::finished, this, [this](int code, QProcess::ExitStatus exit) {
        const auto detail = QString::fromLocal8Bit(m_process.readAllStandardError()).simplified();
        const bool empty = QFileInfo(m_path).size() <= 44;
        // pw-cat 1.6 sets success only on drain. A SIGTERM stop closes
        // libsndfile cleanly but exits 1 on a live capture with no drain.
        const bool cleanStop = m_stopping && exit == QProcess::NormalExit && !empty
                               && (code == 0 || (code == 1 && detail.isEmpty()));
        if (m_error.isEmpty() && !cleanStop) {
            m_error = detail.isEmpty() ? QStringLiteral("Recording stopped before audio was saved.")
                                      : QStringLiteral("Recording stopped. ") + detail.left(180);
        }
        if (empty) {
            QFile::remove(m_path);
            m_path.clear();
        }
        m_stopping = false;
        emit changed();
    });
}

PlaybackRecorder::~PlaybackRecorder() {
    m_process.disconnect(this);
    if (active()) {
        m_process.terminate(); // pw-record closes the WAV file on SIGTERM.
        m_process.waitForFinished(1500);
    }
}

bool PlaybackRecorder::start(const QUrl &folder, const QString &sinkSerial, int rate, QString *error) {
    if (active()) {
        *error = QStringLiteral("A recording is already in progress.");
        return false;
    }
    const auto executable = QStandardPaths::findExecutable(QStringLiteral("pw-record"));
    if (executable.isEmpty()) {
        *error = QStringLiteral("Install PipeWire's pw-record to record playback.");
        return false;
    }
    if (!sinkSerial.toULongLong()) {
        *error = QStringLiteral("Connect a playback output before recording.");
        return false;
    }
    const auto rejectFolder = [this, error](const QString &message) {
        *error = message;
        m_needsFolder = true;
        emit changed();
        return false;
    };
    const auto path = folder.toLocalFile();
    if (!folder.isLocalFile() || !folder.host().isEmpty() || !QDir::isAbsolutePath(path)
        || !QFileInfo(path).isDir()) {
        return rejectFolder(QStringLiteral("Choose a local folder for recordings."));
    }
    // Reserve a private, unique path, including when two takes start in one second.
    const auto stamp = QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss"));
    QTemporaryFile output(QDir(path).filePath("Peacepipe-" + stamp + "-XXXXXX.wav"));
    if (!output.open())
        return rejectFolder(QStringLiteral("Cannot create recording. ") + output.errorString());
    const auto name = output.fileName();
    output.close();
    // Never use the default source. Pin the monitor by serial, so even a
    // recycled node ID cannot redirect recording to a microphone.
    const QString properties = QStringLiteral(
        "{ stream.capture.sink=true node.dont-fallback=true node.dont-reconnect=true "
        "node.dont-move=true node.name=peacepipe.recorder media.name=Peacepipe-REC }");
    m_process.start(executable, {"--target", sinkSerial, "-P", properties,
                                 "--rate", QString::number(rate), "--format", "s24",
                                 "--channels", "2", name});
    if (!m_process.waitForStarted(1000)) {
        *error = QStringLiteral("Cannot start pw-record. ") + m_process.errorString();
        m_process.kill();
        return false;
    }
    output.setAutoRemove(false);
    m_needsFolder = false;
    m_path = name;
    m_target = sinkSerial;
    m_error.clear();
    m_startedAt = QDateTime::currentMSecsSinceEpoch();
    QTimer::singleShot(3000, this, [this, name] {
        if (active() && m_path == name && QFileInfo(name).size() <= 44)
            stop(QStringLiteral("No audio from the output monitor. Check WirePlumber."));
    });
    return true;
}

void PlaybackRecorder::stop(const QString &reason) {
    if (!active() || m_stopping)
        return;
    m_stopping = true;
    m_error = reason;
    m_process.terminate();
    QTimer::singleShot(1500, this, [this, name = m_path] {
        if (m_stopping && m_path == name)
            m_process.kill();
    });
}

void PlaybackRecorder::checkOutput(const QString &sinkSerial) {
    if (active() && m_target != sinkSerial)
        stop(QStringLiteral("Recording stopped because the output changed."));
}

QJsonObject PlaybackRecorder::status() const {
    return {{"active", active()}, {"stopping", m_stopping}, {"file", m_path},
            {"startedAt", m_startedAt}, {"error", m_error}, {"needsFolder", m_needsFolder}};
}

} // namespace peacepipe

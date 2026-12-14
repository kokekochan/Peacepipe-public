#include "dsp_engine.h"

#include <QCoreApplication>
#include <QTimer>
#include <QTextStream>

#include <pipewire/pipewire.h>

using namespace peacepipe;

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    pw_init(&argc, &argv);
    DspEngine engine(2, qEnvironmentVariable("PEACEPIPE_DSP_NODE_NAME",
                                            QStringLiteral("peacepipe.dsp.test")));
    EqState state = EqState::flat();
    state.bands[4].frequencyHz = 1000;
    state.preventClipping = false;  // Exercise deliberate gain before any attenuation.
    state.bands[4].gainDb = 6.0;
    state.bands[4].q = 1.41;
    engine.setEqState(state);
    QString error;
    if (!engine.start(&error)) {
        QTextStream(stderr) << error << '\n';
        return 1;
    }
    QTimer::singleShot(300000, &app, &QCoreApplication::quit);
    const int result = app.exec();
    engine.stop();
    pw_deinit();
    return result;
}
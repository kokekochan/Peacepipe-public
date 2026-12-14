#pragma once

#include <QByteArrayList>

namespace peacepipe {

// Saved bands and the channel matrix use Peace/APO speaker order. PipeWire's
// 5.0R and 7.0 layouts omit the subwoofer, keeping both surrounds of a pair.
inline int speakerIndex(int channels, int port) {
    return (channels == 5 || channels == 7) && port >= 3 ? port + 1 : port;
}

inline QByteArrayList channelLayout(int channels) {
    static const QByteArrayList positions{"FL", "FR", "FC", "LFE", "RL", "RR", "SL", "SR"};
    if (channels == 1)
        return {"MONO"};
    if (channels < 1 || channels > positions.size())
        return {};
    QByteArrayList layout;
    for (int port = 0; port < channels; ++port)
        layout.append(positions.at(speakerIndex(channels, port)));
    return layout;
}

} // namespace peacepipe

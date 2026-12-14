#include "peacepipe/compat/Document.h"

#include <utility>

namespace peacepipe::compat {

bool EqBand::operator==(const EqBand& other) const
{
    return index == other.index && enabled == other.enabled &&
           type == other.type && freqHz == other.freqHz &&
           gainDb == other.gainDb && q == other.q &&
           bandwidthOctaves == other.bandwidthOctaves &&
           bandwidth == other.bandwidth && channelMask == other.channelMask;
}

bool EqChannel::operator==(const EqChannel& other) const
{
    return index == other.index && name == other.name &&
           preampDb == other.preampDb &&
           preampExplicit == other.preampExplicit &&
           channelMask == other.channelMask && bands == other.bands &&
           graphicEq == other.graphicEq;
}

bool EqDocument::hasErrors() const
{
    for (const Diagnostic& diagnostic : diagnostics) {
        if (diagnostic.severity == Severity::error)
            return true;
    }
    return false;
}

const char* toString(SourceFormat format)
{
    switch (format) {
    case SourceFormat::unknown:
        return "unknown";
    case SourceFormat::equalizerApo:
        return "equalizer-apo";
    case SourceFormat::autoEqParametric:
        return "autoeq-parametric";
    case SourceFormat::autoEqGraphic:
        return "autoeq-graphic";
    case SourceFormat::peace:
        return "peace";
    }
    return "unknown";
}

const char* toString(FilterType type)
{
    switch (type) {
    case FilterType::peak:
        return "peak";
    case FilterType::lowshelf:
        return "lowshelf";
    case FilterType::highshelf:
        return "highshelf";
    case FilterType::lowpass:
        return "lowpass";
    case FilterType::highpass:
        return "highpass";
    case FilterType::notch:
        return "notch";
    case FilterType::bandpass:
        return "bandpass";
    case FilterType::allpass:
        return "allpass";
    case FilterType::unknown:
        return "unknown";
    }
    return "unknown";
}

const char* toString(Severity severity)
{
    switch (severity) {
    case Severity::info:
        return "info";
    case Severity::warning:
        return "warning";
    case Severity::error:
        return "error";
    }
    return "info";
}

} // namespace peacepipe::compat
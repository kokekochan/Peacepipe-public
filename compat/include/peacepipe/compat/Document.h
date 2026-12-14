#ifndef PEACEPIPE_COMPAT_DOCUMENT_H
#define PEACEPIPE_COMPAT_DOCUMENT_H

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace peacepipe::compat {

// The format a document was read from.  The aliases keep the enum convenient
// for both C-style and CamelCase users.
enum class SourceFormat {
    unknown,
    equalizerApo,
    autoEqParametric,
    autoEqGraphic,
    peace,

    Unknown = unknown,
    EqualizerApo = equalizerApo,
    EqualizerAPO = equalizerApo,
    APO = equalizerApo,
    AutoEqParametric = autoEqParametric,
    AutoEqGraphic = autoEqGraphic,
    AutoEq = autoEqParametric,
    Peace = peace,
    PeaceIni = peace
};

using Format = SourceFormat;

enum class FilterType {
    peak,
    lowshelf,
    highshelf,
    lowpass,
    highpass,
    notch,
    bandpass,
    allpass,
    unknown,

    Peak = peak,
    LowShelf = lowshelf,
    HighShelf = highshelf,
    LowPass = lowpass,
    HighPass = highpass,
    Notch = notch,
    BandPass = bandpass,
    AllPass = allpass,
    Unknown = unknown
};

enum class Severity {
    info,
    warning,
    error,

    Info = info,
    Warning = warning,
    Error = error
};

namespace ChannelBit {
constexpr std::uint32_t left = 1u << 0;
constexpr std::uint32_t right = 1u << 1;
constexpr std::uint32_t center = 1u << 2;
constexpr std::uint32_t sub = 1u << 3;
constexpr std::uint32_t rearLeft = 1u << 4;
constexpr std::uint32_t rearRight = 1u << 5;
constexpr std::uint32_t sideLeft = 1u << 6;
constexpr std::uint32_t sideRight = 1u << 7;
constexpr std::uint32_t all = left | right | center | sub | rearLeft | rearRight |
                             sideLeft | sideRight;

constexpr std::uint32_t L = left;
constexpr std::uint32_t R = right;
constexpr std::uint32_t C = center;
constexpr std::uint32_t SUB = sub;
constexpr std::uint32_t RL = rearLeft;
constexpr std::uint32_t RR = rearRight;
constexpr std::uint32_t SL = sideLeft;
constexpr std::uint32_t SR = sideRight;
constexpr std::uint32_t ALL = all;
} // namespace ChannelBit

// A neutral channel selection.  bits is zero when a source uses channel names
// that cannot be mapped to the standard surround layout; text always retains
// the original expression.
struct ChannelMask {
    std::uint32_t bits = 0;
    std::string text;

    bool operator==(const ChannelMask& other) const
    {
        return bits == other.bits && text == other.text;
    }
    bool operator!=(const ChannelMask& other) const { return !(*this == other); }
};

struct Diagnostic {
    // One-based source line.  Zero denotes a whole-document diagnostic.
    std::size_t line = 0;
    Severity severity = Severity::info;
    std::string message;

    bool operator==(const Diagnostic& other) const
    {
        return line == other.line && severity == other.severity &&
               message == other.message;
    }
};

struct EqBand {
    int index = 0;
    bool enabled = true;
    FilterType type = FilterType::peak;
    double freqHz = 0.0;
    double gainDb = 0.0;

    // Exactly the values supplied by the source are retained.  APO's BW value
    // is expressed in octaves; AutoEq and Peace normally provide Q.
    std::optional<double> q;
    std::optional<double> bandwidthOctaves;
    // Convenience alias for compatibility readers that call APO's BW value
    // simply "bandwidth".  It is in octaves, not Hz.
    std::optional<double> bandwidth;

    std::optional<ChannelMask> channelMask;

    bool operator==(const EqBand& other) const;
    bool operator!=(const EqBand& other) const { return !(*this == other); }
};

struct GraphicEqBand {
    int index = 0;
    double freqHz = 0.0;
    double gainDb = 0.0;
    std::optional<ChannelMask> channelMask;

    bool operator==(const GraphicEqBand& other) const
    {
        return index == other.index && freqHz == other.freqHz &&
               gainDb == other.gainDb && channelMask == other.channelMask;
    }
    bool operator!=(const GraphicEqBand& other) const
    {
        return !(*this == other);
    }
};

struct IncludeDirective {
    std::size_t line = 0;
    std::string path;

    bool operator==(const IncludeDirective& other) const
    {
        return line == other.line && path == other.path;
    }
};

// Non-EQ data is retained instead of being thrown away.  In INI files section
// is the section name (without brackets); for APO it is normally empty.
struct MetadataEntry {
    std::size_t line = 0;
    std::string section;
    std::string key;
    std::string value;

    bool operator==(const MetadataEntry& other) const
    {
        return line == other.line && section == other.section &&
               key == other.key && value == other.value;
    }
};

// A line that the parser recognized as meaningful but could not represent in
// the neutral model.  The diagnostic explains why it was not applied.
struct UnsupportedEntry {
    std::size_t line = 0;
    std::string section;
    std::string text;

    bool operator==(const UnsupportedEntry& other) const
    {
        return line == other.line && section == other.section &&
               text == other.text;
    }
};

// A channel-specific Peace bank.  Index 1 corresponds to [Frequencies1],
// [Gains1], [Qualities1], etc.  The unsuffixed bank remains in EqDocument::bands.
struct EqChannel {
    int index = 0;
    std::string name;
    double preampDb = 0.0;
    // true only when PreAmp<N> was present.  Otherwise preampDb inherits the
    // document's master preamp.
    bool preampExplicit = false;
    std::optional<ChannelMask> channelMask;
    std::vector<EqBand> bands;
    std::optional<std::vector<GraphicEqBand>> graphicEq;

    bool operator==(const EqChannel& other) const;
    bool operator!=(const EqChannel& other) const { return !(*this == other); }
};

struct EqDocument {
    SourceFormat sourceFormat = SourceFormat::unknown;
    std::string sourceName;

    double preampDb = 0.0;
    std::vector<EqBand> bands;
    std::optional<std::vector<GraphicEqBand>> graphicEq;

    // Peace speaker/channel banks are deliberately separate from bands; they
    // are not flattened onto the master bank.
    std::vector<EqChannel> channels;

    std::vector<IncludeDirective> includes;
    std::vector<MetadataEntry> metadata;
    std::vector<UnsupportedEntry> unsupported;
    std::vector<Diagnostic> diagnostics;

    bool hasErrors() const;
};

const char* toString(SourceFormat format);
const char* toString(FilterType type);
const char* toString(Severity severity);

} // namespace peacepipe::compat

#endif // PEACEPIPE_COMPAT_DOCUMENT_H
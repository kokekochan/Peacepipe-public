#include "Internal.h"

#include "Common.h"

#include <cctype>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace peacepipe::compat::detail {
namespace {

struct PeaceEntry {
    std::size_t line = 0;
    std::string section;
    std::string key;
    std::string value;
};

struct PeaceSection {
    std::string name;
    std::string lowerName;
    std::vector<PeaceEntry> entries;
};

struct NumberValue {
    double value = 0.0;
    std::size_t line = 0;
    std::string key;
    std::string raw;
};

struct IntValue {
    int value = 0;
    std::size_t line = 0;
    std::string key;
    std::string raw;
};

struct BankData {
    bool frequencySection = false;
    bool gainSection = false;
    bool qualitySection = false;
    bool filterSection = false;
    bool disabledSection = false;

    std::map<int, NumberValue> frequencies;
    std::map<int, NumberValue> gains;
    std::map<int, NumberValue> qualities;
    std::map<int, IntValue> filters;
    std::map<int, bool> disabled;
};

enum class SectionKind {
    unknown,
    general,
    frequencies,
    gains,
    qualities,
    filters,
    disabled,
    speakers
};

bool parseKeyIndex(std::string_view key, std::string_view prefix, int& index,
                   bool allowBare = false, int bareValue = 0)
{
    if (!istartsWith(key, prefix))
        return false;
    const std::string suffix = lower(key.substr(prefix.size()));
    if (suffix.empty()) {
        if (!allowBare)
            return false;
        index = bareValue;
        return true;
    }
    if (!std::all_of(suffix.begin(), suffix.end(), [](unsigned char c) {
            return std::isdigit(c) != 0;
        }))
        return false;
    char* end = nullptr;
    const long value = std::strtol(suffix.c_str(), &end, 10);
    if (end == suffix.c_str() || *end != '\0' || value < 0 || value > 100000)
        return false;
    index = static_cast<int>(value);
    return true;
}

bool splitSuffixedSection(const std::string& lowerName,
                          const std::string& base, int& suffix)
{
    if (lowerName == base) {
        suffix = 0;
        return true;
    }
    if (!istartsWith(lowerName, base))
        return false;
    const std::string tail = lowerName.substr(base.size());
    if (tail.empty() ||
        !std::all_of(tail.begin(), tail.end(), [](unsigned char c) {
            return std::isdigit(c) != 0;
        }))
        return false;
    char* end = nullptr;
    const long value = std::strtol(tail.c_str(), &end, 10);
    if (end == tail.c_str() || *end != '\0' || value < 0 || value > 100000)
        return false;
    suffix = static_cast<int>(value);
    return true;
}

SectionKind classifySection(const std::string& lowerName, int& suffix)
{
    if (lowerName == "general") {
        suffix = 0;
        return SectionKind::general;
    }
    if (lowerName == "speakers") {
        suffix = 0;
        return SectionKind::speakers;
    }
    if (splitSuffixedSection(lowerName, "frequencies", suffix))
        return SectionKind::frequencies;
    if (splitSuffixedSection(lowerName, "gains", suffix))
        return SectionKind::gains;
    if (splitSuffixedSection(lowerName, "qualities", suffix))
        return SectionKind::qualities;
    if (splitSuffixedSection(lowerName, "filters", suffix))
        return SectionKind::filters;
    if (splitSuffixedSection(lowerName, "disabled", suffix))
        return SectionKind::disabled;
    return SectionKind::unknown;
}

std::string unquote(std::string value)
{
    value = trim(value);
    if (value.size() >= 2 &&
        ((value.front() == '"' && value.back() == '"') ||
         (value.front() == '\'' && value.back() == '\'')))
        return value.substr(1, value.size() - 2);
    return value;
}

void addMetadata(EqDocument& document, const PeaceEntry& entry)
{
    document.metadata.push_back(
        {entry.line, entry.section, entry.key, entry.value});
}

void addUnsupportedEntry(EqDocument& document, const PeaceEntry& entry)
{
    addUnsupported(document, entry.line, entry.section,
                   entry.key + "=" + entry.value);
}

void storeNumber(EqDocument& document, std::map<int, NumberValue>& destination,
                 int index, const PeaceEntry& entry, std::string_view what)
{
    double value = 0.0;
    if (!parseWholeNumber(unquote(entry.value), value)) {
        addDiagnostic(document, entry.line, Severity::error,
                      "Invalid " + std::string(what) + " value '" +
                          entry.value + "' for index " +
                          std::to_string(index));
        addMetadata(document, entry);
        addUnsupportedEntry(document, entry);
        return;
    }
    const auto found = destination.find(index);
    if (found != destination.end() && found->second.raw != entry.value) {
        addDiagnostic(document, entry.line, Severity::warning,
                      "Duplicate " + std::string(what) + " index " +
                          std::to_string(index) + "; the last value is used");
    }
    destination[index] = {value, entry.line, entry.key, entry.value};
}

FilterType peaceFilterType(int code)
{
    switch (code) {
    case 0:
        return FilterType::peak;
    case 1:
    case 10:
    case 12:
        return FilterType::lowpass;
    case 2:
    case 11:
    case 13:
        return FilterType::highpass;
    case 3:
        return FilterType::bandpass;
    case 4:
    case 8:
    case 14:
    case 16:
        return FilterType::lowshelf;
    case 5:
    case 9:
    case 15:
    case 17:
        return FilterType::highshelf;
    case 6:
        return FilterType::notch;
    case 7:
        return FilterType::allpass;
    default:
        return FilterType::unknown;
    }
}

std::string sectionDisplayName(SectionKind kind, int suffix)
{
    std::string base;
    switch (kind) {
    case SectionKind::frequencies:
        base = "Frequencies";
        break;
    case SectionKind::gains:
        base = "Gains";
        break;
    case SectionKind::qualities:
        base = "Qualities";
        break;
    case SectionKind::filters:
        base = "Filters";
        break;
    case SectionKind::disabled:
        base = "Disabled";
        break;
    default:
        return {};
    }
    return suffix == 0 ? base : base + std::to_string(suffix);
}

void warnUnrepresentedValues(EqDocument& document, const BankData& bank,
                             SectionKind kind, int suffix,
                             const std::map<int, NumberValue>& values,
                             const std::map<int, NumberValue>& frequencies)
{
    (void)bank;
    for (const auto& item : values) {
        if (frequencies.find(item.first) != frequencies.end())
            continue;
        const NumberValue& value = item.second;
        addDiagnostic(document, value.line, Severity::warning,
                      sectionDisplayName(kind, suffix) + " entry " +
                          value.key + " has no matching frequency and was " +
                          "retained as unsupported data");
        addUnsupported(document, value.line,
                       sectionDisplayName(kind, suffix),
                       value.key + "=" + value.raw);
    }
}

std::vector<EqBand> buildBands(EqDocument& document, BankData& bank,
                               SectionKind kind, int suffix,
                               const std::map<int, NumberValue>* fallbackFreqs,
                               std::optional<ChannelMask> channelMask)
{
    const std::map<int, NumberValue>* frequencies = &bank.frequencies;
    if (frequencies->empty() && fallbackFreqs && !fallbackFreqs->empty()) {
        frequencies = fallbackFreqs;
        if (bank.gainSection || bank.qualitySection || bank.filterSection) {
            addDiagnostic(document, 0, Severity::info,
                          sectionDisplayName(kind, suffix) +
                              " has values but no frequencies; the master "
                              "frequencies are used");
        }
    }

    std::vector<EqBand> bands;
    if (frequencies->empty()) {
        if (!bank.gains.empty() || !bank.qualities.empty() ||
            !bank.filters.empty()) {
            addDiagnostic(document, 0, Severity::warning,
                          sectionDisplayName(kind, suffix) +
                              " has no frequencies; gain/quality/filter data "
                              "was retained as unsupported data");
            for (const auto& item : bank.gains) {
                addUnsupported(document, item.second.line,
                               sectionDisplayName(SectionKind::gains, suffix),
                               item.second.key + "=" + item.second.raw);
            }
            for (const auto& item : bank.qualities) {
                addUnsupported(document, item.second.line,
                               sectionDisplayName(SectionKind::qualities,
                                                  suffix),
                               item.second.key + "=" + item.second.raw);
            }
            for (const auto& item : bank.filters) {
                addUnsupported(document, item.second.line,
                               sectionDisplayName(SectionKind::filters,
                                                  suffix),
                               item.second.key + "=" + item.second.raw);
            }
        }
        return bands;
    }

    for (const auto& item : *frequencies) {
        const int index = item.first;
        EqBand band;
        band.index = index;
        band.freqHz = item.second.value;
        band.channelMask = channelMask;

        const auto gain = bank.gains.find(index);
        if (gain != bank.gains.end())
            band.gainDb = gain->second.value;
        else
            band.gainDb = 0.0; // Missing GainN means an untweaked band.

        const auto quality = bank.qualities.find(index);
        if (quality != bank.qualities.end())
            band.q = quality->second.value;

        const auto filter = bank.filters.find(index);
        if (filter != bank.filters.end()) {
            band.type = peaceFilterType(filter->second.value);
            if (band.type == FilterType::unknown) {
                addDiagnostic(document, filter->second.line,
                              Severity::warning,
                              "Unknown Peace filter code " +
                                  std::to_string(filter->second.value) +
                                  " for band " + std::to_string(index));
            }
        }

        const auto disabled = bank.disabled.find(index);
        if (disabled != bank.disabled.end())
            band.enabled = !disabled->second;

        bands.push_back(std::move(band));
    }

    if (!bank.gains.empty())
        warnUnrepresentedValues(document, bank, SectionKind::gains, suffix,
                                bank.gains, *frequencies);
    if (!bank.qualities.empty())
        warnUnrepresentedValues(document, bank, SectionKind::qualities, suffix,
                                bank.qualities, *frequencies);
    if (!bank.filters.empty()) {
        for (const auto& item : bank.filters) {
            if (frequencies->find(item.first) == frequencies->end()) {
                addDiagnostic(document, item.second.line, Severity::warning,
                              "Filter" + std::to_string(item.first) +
                                  " has no matching frequency");
            }
        }
    }
    return bands;
}

std::vector<GraphicEqBand> graphicFromBands(const std::vector<EqBand>& bands)
{
    std::vector<GraphicEqBand> graphic;
    graphic.reserve(bands.size());
    for (const EqBand& band : bands) {
        GraphicEqBand graphicBand;
        graphicBand.index = band.index;
        graphicBand.freqHz = band.freqHz;
        graphicBand.gainDb = band.gainDb;
        graphicBand.channelMask = band.channelMask;
        graphic.push_back(std::move(graphicBand));
    }
    return graphic;
}

} // namespace

EqDocument parsePeaceAs(std::string_view text, std::string_view sourceName)
{
    EqDocument document;
    document.sourceFormat = SourceFormat::peace;
    document.sourceName = std::string(sourceName);

    std::vector<PeaceSection> sections;
    std::map<std::string, std::size_t> sectionIndices;
    std::optional<std::size_t> currentSection;

    for (const SourceLine& sourceLine : splitLines(text)) {
        const std::string line = trim(sourceLine.text);
        if (line.empty() || line.front() == ';' || line.front() == '#')
            continue;

        if (line.front() == '[') {
            if (line.size() < 3 || line.back() != ']') {
                addDiagnostic(document, sourceLine.number, Severity::error,
                              "Malformed INI section header '" + line + "'");
                addUnsupported(document, sourceLine.number, {}, line);
                currentSection.reset();
                continue;
            }
            const std::string name = trim(line.substr(1, line.size() - 2));
            if (name.empty()) {
                addDiagnostic(document, sourceLine.number, Severity::error,
                              "Empty INI section header");
                addUnsupported(document, sourceLine.number, {}, line);
                currentSection.reset();
                continue;
            }
            const std::string lowerName = lower(name);
            auto found = sectionIndices.find(lowerName);
            if (found == sectionIndices.end()) {
                sectionIndices.emplace(lowerName, sections.size());
                sections.push_back({name, lowerName, {}});
                currentSection = sections.size() - 1;
            } else {
                // Repeated names are intentional in Peace presets (notably
                // [General]); append rather than replacing their entries.
                currentSection = found->second;
            }
            continue;
        }

        if (!currentSection) {
            addDiagnostic(document, sourceLine.number, Severity::error,
                          "INI entry appears before any section: '" + line +
                              "'");
            addUnsupported(document, sourceLine.number, {}, line);
            continue;
        }

        const std::size_t equals = line.find('=');
        if (equals == std::string::npos) {
            addDiagnostic(document, sourceLine.number, Severity::error,
                          "Malformed INI line (expected key=value): '" + line +
                              "'");
            addUnsupported(document, sourceLine.number,
                           sections[*currentSection].name, line);
            continue;
        }

        PeaceEntry entry;
        entry.line = sourceLine.number;
        entry.section = sections[*currentSection].name;
        entry.key = trim(line.substr(0, equals));
        entry.value = trim(line.substr(equals + 1));
        if (entry.key.empty()) {
            addDiagnostic(document, sourceLine.number, Severity::error,
                          "INI entry has an empty key");
            addUnsupported(document, sourceLine.number, entry.section, line);
            continue;
        }
        sections[*currentSection].entries.push_back(std::move(entry));
    }

    std::map<int, BankData> banks;
    std::map<int, double> preamps;
    std::map<int, bool> preampExplicit;
    std::map<int, bool> graphicFlags;
    std::map<int, std::string> speakerNames;
    std::map<int, ChannelMask> speakerMasks;

    for (const PeaceSection& section : sections) {
        int suffix = 0;
        const SectionKind kind = classifySection(section.lowerName, suffix);
        if (kind == SectionKind::unknown) {
            for (const PeaceEntry& entry : section.entries)
                addMetadata(document, entry);
            continue;
        }

        if (kind == SectionKind::speakers) {
            for (const PeaceEntry& entry : section.entries) {
                // Speaker records are metadata too; they additionally provide
                // names and channel masks for the channel banks below.
                addMetadata(document, entry);
                int index = 0;
                if (parseKeyIndex(entry.key, "SpeakerName", index, false)) {
                    speakerNames[index] = unquote(entry.value);
                } else if (parseKeyIndex(entry.key, "SpeakerTargets", index,
                                         false)) {
                    speakerMasks[index] = makeChannelMask(unquote(entry.value));
                } else if (!parseKeyIndex(entry.key, "SpeakerId", index,
                                          false)) {
                    addDiagnostic(document, entry.line, Severity::info,
                                  "Speaker key '" + entry.key +
                                      "' retained as metadata");
                }
            }
            continue;
        }

        if (kind == SectionKind::general) {
            for (const PeaceEntry& entry : section.entries) {
                const std::string key = lower(entry.key);
                int index = 0;
                if (parseKeyIndex(key, "preamp", index, true, 0)) {
                    double value = 0.0;
                    if (parseWholeNumber(unquote(entry.value), value)) {
                        preamps[index] = value;
                        preampExplicit[index] = true;
                    } else {
                        addDiagnostic(document, entry.line, Severity::error,
                                      "Invalid " + entry.key + " value '" +
                                          entry.value + "'");
                        addMetadata(document, entry);
                        addUnsupportedEntry(document, entry);
                    }
                } else if (parseKeyIndex(key, "graphiceq", index, true, 0)) {
                    const std::string value = lower(unquote(entry.value));
                    int flag = 0;
                    if (value == "true") {
                        flag = 1;
                    } else if (value == "false") {
                        flag = 0;
                    } else if (!parseInteger(value, flag)) {
                        addDiagnostic(document, entry.line, Severity::error,
                                      "Invalid GraphicEQ flag '" +
                                          entry.value + "'");
                        addMetadata(document, entry);
                        addUnsupportedEntry(document, entry);
                        continue;
                    }
                    graphicFlags[index] = flag != 0;
                } else {
                    // Description, Routing, and future general settings.
                    addMetadata(document, entry);
                }
            }
            continue;
        }

        BankData& bank = banks[suffix];
        switch (kind) {
        case SectionKind::frequencies:
            bank.frequencySection = true;
            break;
        case SectionKind::gains:
            bank.gainSection = true;
            break;
        case SectionKind::qualities:
            bank.qualitySection = true;
            break;
        case SectionKind::filters:
            bank.filterSection = true;
            break;
        case SectionKind::disabled:
            bank.disabledSection = true;
            break;
        default:
            break;
        }

        for (const PeaceEntry& entry : section.entries) {
            const std::string key = lower(entry.key);
            int index = 0;
            if (kind == SectionKind::frequencies &&
                parseKeyIndex(key, "frequency", index, false)) {
                storeNumber(document, bank.frequencies, index, entry,
                            "Frequency");
            } else if (kind == SectionKind::gains &&
                       parseKeyIndex(key, "gain", index, false)) {
                storeNumber(document, bank.gains, index, entry, "Gain");
            } else if (kind == SectionKind::qualities &&
                       parseKeyIndex(key, "quality", index, false)) {
                storeNumber(document, bank.qualities, index, entry,
                            "Quality");
            } else if (kind == SectionKind::filters &&
                       parseKeyIndex(key, "filter", index, true, 1)) {
                int code = 0;
                if (parseInteger(unquote(entry.value), code)) {
                    bank.filters[index] = {code, entry.line, entry.key,
                                           entry.value};
                } else {
                    addDiagnostic(document, entry.line, Severity::error,
                                  "Invalid Peace filter code '" + entry.value +
                                      "'");
                    addUnsupportedEntry(document, entry);
                }
                // Keep the raw code because Peace distinguishes filter
                // variants (Butterworth/Linkwitz/slope) that the neutral
                // FilterType intentionally collapses.
                addMetadata(document, entry);
            } else if (kind == SectionKind::disabled &&
                       parseKeyIndex(key, "disabled", index, true, 1)) {
                int flag = 0;
                if (parseInteger(unquote(entry.value), flag)) {
                    bank.disabled[index] = flag != 0;
                } else {
                    addDiagnostic(document, entry.line, Severity::error,
                                  "Invalid Disabled flag '" + entry.value +
                                      "'");
                    addUnsupportedEntry(document, entry);
                }
                addMetadata(document, entry);
            } else {
                addDiagnostic(document, entry.line, Severity::warning,
                              "Unsupported key '" + entry.key + "' in [" +
                                  entry.section + "']; retained as metadata");
                addMetadata(document, entry);
            }
        }
    }

    BankData& master = banks[0];
    document.preampDb = preamps.count(0) ? preamps[0] : 0.0;
    document.bands =
        buildBands(document, master, SectionKind::frequencies, 0, nullptr,
                   std::nullopt);

    const bool masterGraphic = graphicFlags.count(0) && graphicFlags[0];
    if (masterGraphic)
        document.graphicEq = graphicFromBands(document.bands);

    std::set<int> channelIndices;
    for (const auto& item : banks) {
        if (item.first > 0)
            channelIndices.insert(item.first);
    }
    for (const auto& item : preamps) {
        if (item.first > 0)
            channelIndices.insert(item.first);
    }
    for (const auto& item : graphicFlags) {
        if (item.first > 0)
            channelIndices.insert(item.first);
    }

    const std::map<int, NumberValue>* masterFrequencies =
        master.frequencies.empty() ? nullptr : &master.frequencies;

    for (int index : channelIndices) {
        BankData& bank = banks[index];
        EqChannel channel;
        channel.index = index;
        const auto name = speakerNames.find(index);
        if (name != speakerNames.end())
            channel.name = name->second;
        const auto mask = speakerMasks.find(index);
        if (mask != speakerMasks.end())
            channel.channelMask = mask->second;

        const auto preamp = preamps.find(index);
        if (preamp != preamps.end()) {
            channel.preampDb = preamp->second;
            channel.preampExplicit = true;
        } else {
            channel.preampDb = document.preampDb;
            channel.preampExplicit = false;
        }

        channel.bands =
            buildBands(document, bank, SectionKind::frequencies, index,
                       masterFrequencies, channel.channelMask);

        const auto graphicFlag = graphicFlags.find(index);
        const bool channelGraphic = graphicFlag != graphicFlags.end()
                                        ? graphicFlag->second
                                        : masterGraphic;
        if (channelGraphic)
            channel.graphicEq = graphicFromBands(channel.bands);

        document.channels.push_back(std::move(channel));
    }

    return document;
}

} // namespace peacepipe::compat::detail

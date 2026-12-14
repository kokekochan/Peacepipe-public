#include "Internal.h"

#include "Common.h"

#include <cctype>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace peacepipe::compat::detail {
namespace {

struct FilterCode {
    FilterType type = FilterType::unknown;
    bool recognized = false;
};

FilterCode filterCode(std::string_view code)
{
    const std::string value = lower(code);
    if (value == "pk" || value == "peq" || value == "peak")
        return {FilterType::peak, true};
    if (value == "ls" || value == "lsc" || value == "lshelf" ||
        value == "lowshelf")
        return {FilterType::lowshelf, true};
    if (value == "hs" || value == "hsc" || value == "hshelf" ||
        value == "highshelf")
        return {FilterType::highshelf, true};
    if (value == "lp" || value == "lpq" || value == "lowpass")
        return {FilterType::lowpass, true};
    if (value == "hp" || value == "hpq" || value == "highpass")
        return {FilterType::highpass, true};
    if (value == "no" || value == "notch")
        return {FilterType::notch, true};
    if (value == "bp" || value == "bpq" || value == "bandpass")
        return {FilterType::bandpass, true};
    if (value == "ap" || value == "allpass")
        return {FilterType::allpass, true};
    return {};
}

bool isUnitWord(std::string_view word)
{
    const std::string value = lower(word);
    return value == "hz" || value == "khz" || value == "db" ||
           value == "db/oct" || value == "db/octave" || value == "oct" ||
           value == "octave" || value == "octaves";
}

void parseFilterLine(EqDocument& document, const SourceLine& sourceLine,
                     std::string_view command, std::string_view payload,
                     std::optional<ChannelMask> channelMask)
{
    EqBand band;
    band.channelMask = channelMask;

    int explicitIndex = 0;
    const std::string numberPart = trim(command.substr(6));
    const bool hasExplicitIndex =
        !numberPart.empty() && parseInteger(numberPart, explicitIndex);
    if (!numberPart.empty() && !hasExplicitIndex) {
        addDiagnostic(document, sourceLine.number, Severity::error,
                      "Malformed Filter number '" + numberPart + "'");
    }
    band.index = hasExplicitIndex
                     ? explicitIndex
                     : static_cast<int>(document.bands.size() + 1);

    std::vector<std::string> tokens = words(payload);
    std::vector<bool> consumed(tokens.size(), false);

    for (std::size_t i = 0; i < tokens.size(); ++i) {
        if (iequals(tokens[i], "on")) {
            band.enabled = true;
            consumed[i] = true;
        } else if (iequals(tokens[i], "off")) {
            band.enabled = false;
            consumed[i] = true;
        }
    }

    bool typeFound = false;
    for (std::size_t i = 0; i < tokens.size(); ++i) {
        if (consumed[i])
            continue;
        const FilterCode code = filterCode(tokens[i]);
        if (code.recognized) {
            band.type = code.type;
            consumed[i] = true;
            typeFound = true;
            break;
        }
    }
    if (!typeFound) {
        band.type = FilterType::unknown;
        // A Filter line without any type is malformed, but retaining an
        // unknown band is more useful than losing the line.
        if (tokens.empty()) {
            addDiagnostic(document, sourceLine.number, Severity::error,
                          "Filter " + std::to_string(band.index) +
                              " has no parameters");
        } else {
            addDiagnostic(document, sourceLine.number, Severity::error,
                          "Filter " + std::to_string(band.index) +
                              " has an unknown filter type");
        }
        addUnsupported(document, sourceLine.number, {}, sourceLine.text);
    }

    bool haveFrequency = false;
    bool haveGain = false;
    for (std::size_t i = 0; i < tokens.size(); ++i) {
        if (consumed[i] || i + 1 >= tokens.size())
            continue;
        if (iequals(tokens[i], "fc") || iequals(tokens[i], "frequency") ||
            iequals(tokens[i], "freq")) {
            double value = 0.0;
            if (parseNumberPrefix(tokens[i + 1], value)) {
                band.freqHz = value;
                haveFrequency = true;
                consumed[i] = true;
                consumed[i + 1] = true;
            } else {
                addDiagnostic(document, sourceLine.number, Severity::error,
                              "Filter " + std::to_string(band.index) +
                                  " has an invalid Fc value '" + tokens[i + 1] +
                                  "'");
            }
        } else if (iequals(tokens[i], "gain")) {
            double value = 0.0;
            if (parseNumberPrefix(tokens[i + 1], value)) {
                band.gainDb = value;
                haveGain = true;
                consumed[i] = true;
                consumed[i + 1] = true;
            } else {
                addDiagnostic(document, sourceLine.number, Severity::error,
                              "Filter " + std::to_string(band.index) +
                                  " has an invalid Gain value '" +
                                  tokens[i + 1] + "'");
            }
        } else if (iequals(tokens[i], "q")) {
            double value = 0.0;
            if (parseNumberPrefix(tokens[i + 1], value)) {
                band.q = value;
                consumed[i] = true;
                consumed[i + 1] = true;
            } else {
                addDiagnostic(document, sourceLine.number, Severity::error,
                              "Filter " + std::to_string(band.index) +
                                  " has an invalid Q value '" + tokens[i + 1] +
                                  "'");
            }
        } else if (iequals(tokens[i], "bw") ||
                   iequals(tokens[i], "bandwidth")) {
            double value = 0.0;
            if (parseNumberPrefix(tokens[i + 1], value)) {
                band.bandwidthOctaves = value;
                band.bandwidth = value;
                consumed[i] = true;
                consumed[i + 1] = true;
            } else {
                addDiagnostic(document, sourceLine.number, Severity::error,
                              "Filter " + std::to_string(band.index) +
                                  " has an invalid BW value '" + tokens[i + 1] +
                                  "'");
            }
        }
    }

    if (!haveFrequency) {
        addDiagnostic(document, sourceLine.number, Severity::error,
                      "Filter " + std::to_string(band.index) + " has no Fc");
    }
    if (!haveGain) {
        // Zero is the neutral gain for AP/NO/LP/HP filters and for a filter
        // whose Gain member was omitted by the source.
        band.gainDb = 0.0;
    }

    std::vector<std::string> unsupportedWords;
    for (std::size_t i = 0; i < tokens.size(); ++i) {
        if (consumed[i])
            continue;
        if (isUnitWord(tokens[i])) {
            consumed[i] = true;
            continue;
        }
        unsupportedWords.push_back(tokens[i]);
    }
    if (!unsupportedWords.empty() && typeFound) {
        std::ostringstream message;
        message << "Filter " << band.index << " has unsupported parameter(s):";
        for (const std::string& word : unsupportedWords)
            message << ' ' << word;
        addDiagnostic(document, sourceLine.number, Severity::warning,
                      message.str());
        addUnsupported(document, sourceLine.number, {}, sourceLine.text);
    }

    document.bands.push_back(std::move(band));
}

void parseGraphicEq(EqDocument& document, const SourceLine& sourceLine,
                    std::string_view payload,
                    std::optional<ChannelMask> channelMask)
{
    if (!document.graphicEq)
        document.graphicEq.emplace();

    std::size_t start = 0;
    while (start <= payload.size()) {
        const std::size_t semicolon = payload.find(';', start);
        const std::size_t length = semicolon == std::string_view::npos
                                       ? payload.size() - start
                                       : semicolon - start;
        const std::string item = trim(payload.substr(start, length));
        if (!item.empty()) {
            // APO writes "frequency gain".  Accept a comma between the two
            // numbers as a convenience without changing the decimal parser.
            std::string normalized = item;
            const std::size_t comma = normalized.find(',');
            if (comma != std::string::npos)
                normalized[comma] = ' ';

            double frequency = 0.0;
            std::size_t consumed = 0;
            const bool haveFrequency =
                parseNumberPrefix(normalized, frequency, &consumed);
            double gain = 0.0;
            const std::string remainder =
                haveFrequency ? trim(normalized.substr(consumed)) : std::string();
            const bool haveGain =
                haveFrequency && parseWholeNumber(remainder, gain);
            if (haveFrequency && haveGain) {
                GraphicEqBand band;
                band.index = static_cast<int>(document.graphicEq->size() + 1);
                band.freqHz = frequency;
                band.gainDb = gain;
                band.channelMask = channelMask;
                document.graphicEq->push_back(std::move(band));
            } else {
                addDiagnostic(document, sourceLine.number, Severity::error,
                              "Malformed GraphicEQ band '" + item + "'");
                addUnsupported(document, sourceLine.number, {}, item);
            }
        }
        if (semicolon == std::string_view::npos)
            break;
        start = semicolon + 1;
    }

    if (trim(payload).empty()) {
        addDiagnostic(document, sourceLine.number, Severity::error,
                      "GraphicEQ command has no frequency/gain pairs");
    }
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

} // namespace

EqDocument parseApoAs(std::string_view text, std::string_view sourceName,
                      SourceFormat format)
{
    EqDocument document;
    document.sourceFormat = format;
    document.sourceName = std::string(sourceName);
    document.preampDb = 0.0;

    std::optional<ChannelMask> currentChannel;

    for (const SourceLine& sourceLine : splitLines(text)) {
        std::string line = trim(sourceLine.text);
        if (line.empty() || line.front() == '#' || line.front() == ';')
            continue;

        const std::size_t hash = line.find('#');
        if (hash != std::string::npos)
            line = trim(line.substr(0, hash));
        if (line.empty())
            continue;

        std::string command;
        std::string payload;
        if (!splitCommand(line, command, payload))
            continue;
        const std::string commandLower = lower(command);

        // Semicolons separate bands in GraphicEQ.  In other APO commands a
        // semicolon preceded by whitespace begins a comment.
        if (commandLower != "graphiceq") {
            const std::size_t semicolon = line.find(';');
            if (semicolon != std::string::npos &&
                (semicolon == 0 ||
                 std::isspace(static_cast<unsigned char>(line[semicolon - 1])))) {
                line = trim(line.substr(0, semicolon));
                if (line.empty())
                    continue;
                splitCommand(line, command, payload);
            }
        }

        if (iequals(command, "preamp")) {
            double value = 0.0;
            if (parseNumberPrefix(payload, value)) {
                document.preampDb = value;
                if (currentChannel) {
                    document.metadata.push_back(
                        {sourceLine.number, {}, "Preamp", payload});
                }
            } else {
                addDiagnostic(document, sourceLine.number, Severity::error,
                              "Malformed Preamp value '" + payload + "'");
                addUnsupported(document, sourceLine.number, {}, sourceLine.text);
            }
            continue;
        }

        if (istartsWith(commandLower, "filter") &&
            (commandLower.size() == 6 ||
             std::isspace(static_cast<unsigned char>(commandLower[6])) ||
             std::isdigit(static_cast<unsigned char>(commandLower[6])))) {
            parseFilterLine(document, sourceLine, command, payload,
                            currentChannel);
            continue;
        }

        if (iequals(command, "graphiceq")) {
            parseGraphicEq(document, sourceLine, payload, currentChannel);
            continue;
        }

        if (iequals(command, "include")) {
            const std::string path = unquote(payload);
            document.includes.push_back({sourceLine.number, path});
            continue;
        }

        if (iequals(command, "device")) {
            document.metadata.push_back(
                {sourceLine.number, {}, "Device", payload});
            continue;
        }

        if (iequals(command, "channel")) {
            document.metadata.push_back(
                {sourceLine.number, {}, "Channel", payload});
            if (payload.empty()) {
                currentChannel.reset();
            } else {
                currentChannel = makeChannelMask(payload);
            }
            continue;
        }

        addDiagnostic(document, sourceLine.number, Severity::warning,
                      "Unsupported APO command: " + command);
        addUnsupported(document, sourceLine.number, {}, sourceLine.text);
    }

    return document;
}

} // namespace peacepipe::compat::detail

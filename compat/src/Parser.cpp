#include <peacepipe/compat/Parser.h>

#include "Internal.h"

#include "Common.h"

#include <fstream>
#include <iterator>
#include <string>

namespace peacepipe::compat {

EqDocument parseApo(std::string_view text, std::string_view sourceName)
{
    return detail::parseApoAs(text, sourceName, SourceFormat::equalizerApo);
}

EqDocument parseEqualizerApo(std::string_view text,
                             std::string_view sourceName)
{
    return parseApo(text, sourceName);
}

EqDocument parseAutoEqParametric(std::string_view text,
                                 std::string_view sourceName)
{
    return detail::parseApoAs(text, sourceName,
                              SourceFormat::autoEqParametric);
}

EqDocument parseAutoEqGraphic(std::string_view text,
                              std::string_view sourceName)
{
    return detail::parseApoAs(text, sourceName, SourceFormat::autoEqGraphic);
}

EqDocument parseAutoEq(std::string_view text, std::string_view sourceName)
{
    const SourceFormat detected = detectSourceFormat(text, sourceName);
    if (detected == SourceFormat::autoEqGraphic)
        return parseAutoEqGraphic(text, sourceName);
    return parseAutoEqParametric(text, sourceName);
}

EqDocument parsePeace(std::string_view text, std::string_view sourceName)
{
    return detail::parsePeaceAs(text, sourceName);
}

EqDocument parse(std::string_view text, SourceFormat format,
                 std::string_view sourceName)
{
    switch (format) {
    case SourceFormat::equalizerApo:
        return parseApo(text, sourceName);
    case SourceFormat::autoEqParametric:
        return parseAutoEqParametric(text, sourceName);
    case SourceFormat::autoEqGraphic:
        return parseAutoEqGraphic(text, sourceName);
    case SourceFormat::peace:
        return parsePeace(text, sourceName);
    case SourceFormat::unknown:
        break;
    }
    return parseAuto(text, sourceName);
}

SourceFormat detectSourceFormat(std::string_view text,
                                std::string_view sourceName)
{
    const std::string name = detail::lower(
        std::filesystem::path(sourceName).filename().string());
    if (name.size() >= 6 &&
        name.compare(name.size() - 6, 6, ".peace") == 0)
        return SourceFormat::peace;
    if (name.find("graphiceq") != std::string::npos)
        return SourceFormat::autoEqGraphic;
    if (name.find("parametriceq") != std::string::npos)
        return SourceFormat::autoEqParametric;

    bool sawSection = false;
    bool sawGraphic = false;
    bool sawFilter = false;
    bool sawApoSpecific = false;

    for (const detail::SourceLine& sourceLine : detail::splitLines(text)) {
        std::string line = detail::trim(sourceLine.text);
        if (line.empty() || line.front() == '#' || line.front() == ';')
            continue;
        if (line.front() == '[') {
            if (line.size() >= 3 && line.back() == ']') {
                sawSection = true;
                break;
            }
            continue;
        }

        std::string command;
        std::string payload;
        if (!detail::splitCommand(line, command, payload))
            continue;
        const std::string lowerCommand = detail::lower(command);
        if (lowerCommand == "graphiceq")
            sawGraphic = true;
        else if (lowerCommand == "filter" ||
                 (detail::istartsWith(lowerCommand, "filter") &&
                  lowerCommand.size() > 6))
            sawFilter = true;
        else if (lowerCommand == "preamp")
            continue;
        else
            sawApoSpecific = true;
    }

    if (sawSection)
        return SourceFormat::peace;
    if (sawGraphic && !sawFilter)
        return SourceFormat::autoEqGraphic;
    if (sawFilter && !sawGraphic && !sawApoSpecific && name.size() >= 4 &&
        name.compare(name.size() - 4, 4, ".txt") == 0)
        return SourceFormat::autoEqParametric;
    return SourceFormat::equalizerApo;
}

EqDocument parseAuto(std::string_view text, std::string_view sourceName)
{
    return parse(text, detectSourceFormat(text, sourceName), sourceName);
}

EqDocument parseFile(const std::filesystem::path& path,
                     SourceFormat format)
{
    std::ifstream stream(path, std::ios::binary);
    if (!stream) {
        EqDocument document;
        document.sourceFormat = format;
        document.sourceName = path.string();
        detail::addDiagnostic(document, 0, Severity::error,
                              "Unable to open preset file: " + path.string());
        return document;
    }
    const std::string text((std::istreambuf_iterator<char>(stream)),
                           std::istreambuf_iterator<char>());
    if (stream.bad()) {
        EqDocument document;
        document.sourceFormat = format;
        document.sourceName = path.string();
        detail::addDiagnostic(document, 0, Severity::error,
                              "Unable to read preset file: " + path.string());
        return document;
    }
    return parse(text, format, path.string());
}

EqDocument parseFile(const std::filesystem::path& path)
{
    std::ifstream stream(path, std::ios::binary);
    if (!stream) {
        EqDocument document;
        document.sourceName = path.string();
        detail::addDiagnostic(document, 0, Severity::error,
                              "Unable to open preset file: " + path.string());
        return document;
    }
    const std::string text((std::istreambuf_iterator<char>(stream)),
                           std::istreambuf_iterator<char>());
    if (stream.bad()) {
        EqDocument document;
        document.sourceName = path.string();
        detail::addDiagnostic(document, 0, Severity::error,
                              "Unable to read preset file: " + path.string());
        return document;
    }
    return parseAuto(text, path.string());
}

} // namespace peacepipe::compat
#ifndef PEACEPIPE_COMPAT_SRC_COMMON_H
#define PEACEPIPE_COMPAT_SRC_COMMON_H

#include <peacepipe/compat/Document.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <string>
#include <string_view>
#include <vector>

namespace peacepipe::compat::detail {

struct SourceLine {
    std::size_t number = 0;
    std::string text;
};

inline std::string trim(std::string_view value)
{
    std::size_t first = 0;
    while (first < value.size() &&
           std::isspace(static_cast<unsigned char>(value[first])))
        ++first;
    std::size_t last = value.size();
    while (last > first &&
           std::isspace(static_cast<unsigned char>(value[last - 1])))
        --last;
    return std::string(value.substr(first, last - first));
}

inline std::string lower(std::string_view value)
{
    std::string result;
    result.reserve(value.size());
    for (unsigned char c : value)
        result.push_back(static_cast<char>(std::tolower(c)));
    return result;
}

inline bool iequals(std::string_view a, std::string_view b)
{
    if (a.size() != b.size())
        return false;
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(a[i])) !=
            std::tolower(static_cast<unsigned char>(b[i])))
            return false;
    }
    return true;
}

inline bool istartsWith(std::string_view value, std::string_view prefix)
{
    if (value.size() < prefix.size())
        return false;
    return iequals(value.substr(0, prefix.size()), prefix);
}

inline std::string stripBom(std::string value)
{
    if (value.size() >= 3 &&
        static_cast<unsigned char>(value[0]) == 0xEF &&
        static_cast<unsigned char>(value[1]) == 0xBB &&
        static_cast<unsigned char>(value[2]) == 0xBF)
        value.erase(0, 3);
    return value;
}

inline std::vector<SourceLine> splitLines(std::string_view text)
{
    std::vector<SourceLine> lines;
    std::size_t position = 0;
    std::size_t number = 1;
    while (position <= text.size()) {
        const std::size_t end = text.find('\n', position);
        const std::size_t length =
            end == std::string_view::npos ? text.size() - position
                                          : end - position;
        std::string line(text.substr(position, length));
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        if (number == 1)
            line = stripBom(std::move(line));
        lines.push_back({number, std::move(line)});
        if (end == std::string_view::npos)
            break;
        position = end + 1;
        ++number;
    }
    return lines;
}

inline bool parseNumberPrefix(std::string_view text, double& result,
                              std::size_t* consumed = nullptr)
{
    const std::string copy = trim(text);
    if (copy.empty())
        return false;
    char* end = nullptr;
    const double value = std::strtod(copy.c_str(), &end);
    if (end == copy.c_str() || !std::isfinite(value))
        return false;
    if (consumed)
        *consumed = static_cast<std::size_t>(end - copy.c_str());
    result = value;
    return true;
}

inline bool parseWholeNumber(std::string_view text, double& result)
{
    const std::string copy = trim(text);
    std::size_t consumed = 0;
    if (!parseNumberPrefix(copy, result, &consumed))
        return false;
    while (consumed < copy.size() &&
           std::isspace(static_cast<unsigned char>(copy[consumed])))
        ++consumed;
    return consumed == copy.size();
}

inline bool parseInteger(std::string_view text, int& result)
{
    const std::string copy = trim(text);
    if (copy.empty())
        return false;
    char* end = nullptr;
    const long value = std::strtol(copy.c_str(), &end, 10);
    if (end == copy.c_str())
        return false;
    while (*end != '\0' && std::isspace(static_cast<unsigned char>(*end)))
        ++end;
    if (*end != '\0')
        return false;
    result = static_cast<int>(value);
    return true;
}

// Splits "Filter 1: ON PK ..." into "Filter 1" and "ON PK ...".  For commands
// without a colon, the first whitespace-delimited word is the command.
inline bool splitCommand(std::string_view line, std::string& command,
                         std::string& payload)
{
    const std::size_t colon = line.find(':');
    if (colon != std::string_view::npos) {
        command = trim(line.substr(0, colon));
        payload = trim(line.substr(colon + 1));
        return !command.empty();
    }
    const std::size_t whitespace = line.find_first_of(" \t");
    if (whitespace == std::string_view::npos) {
        command = trim(line);
        payload.clear();
        return !command.empty();
    }
    command = trim(line.substr(0, whitespace));
    payload = trim(line.substr(whitespace + 1));
    return !command.empty();
}

inline std::vector<std::string> words(std::string_view text)
{
    std::vector<std::string> result;
    std::size_t i = 0;
    while (i < text.size()) {
        while (i < text.size() &&
               std::isspace(static_cast<unsigned char>(text[i])))
            ++i;
        const std::size_t start = i;
        while (i < text.size() &&
               !std::isspace(static_cast<unsigned char>(text[i])))
            ++i;
        if (i > start)
            result.emplace_back(text.substr(start, i - start));
    }
    return result;
}

inline void addDiagnostic(EqDocument& document, std::size_t line,
                          Severity severity, std::string message)
{
    document.diagnostics.push_back({line, severity, std::move(message)});
}

inline void addUnsupported(EqDocument& document, std::size_t line,
                           std::string section, std::string text)
{
    document.unsupported.push_back(
        {line, std::move(section), std::move(text)});
}

inline ChannelMask makeChannelMask(std::string_view text)
{
    ChannelMask mask;
    mask.text = trim(text);
    const std::string upper = lower(mask.text);
    std::string token;
    auto addToken = [&]() {
        if (token.empty())
            return;
        if (token == "all")
            mask.bits |= ChannelBit::all;
        else if (token == "l" || token == "left" || token == "fl")
            mask.bits |= ChannelBit::left;
        else if (token == "r" || token == "right" || token == "fr")
            mask.bits |= ChannelBit::right;
        else if (token == "c" || token == "center" || token == "centre" ||
                 token == "fc")
            mask.bits |= ChannelBit::center;
        else if (token == "sub" || token == "lfe" || token == "subwoofer")
            mask.bits |= ChannelBit::sub;
        else if (token == "rl" || token == "rearleft" || token == "rear-left")
            mask.bits |= ChannelBit::rearLeft;
        else if (token == "rr" || token == "rearright" ||
                 token == "rear-right")
            mask.bits |= ChannelBit::rearRight;
        else if (token == "sl" || token == "sideleft" || token == "side-left")
            mask.bits |= ChannelBit::sideLeft;
        else if (token == "sr" || token == "sideright" ||
                 token == "side-right")
            mask.bits |= ChannelBit::sideRight;
        token.clear();
    };
    for (char c : upper) {
        if (std::isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '_')
            token.push_back(c);
        else
            addToken();
    }
    addToken();
    return mask;
}

} // namespace peacepipe::compat::detail

#endif // PEACEPIPE_COMPAT_SRC_COMMON_H
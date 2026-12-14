#ifndef PEACEPIPE_COMPAT_PARSER_H
#define PEACEPIPE_COMPAT_PARSER_H

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

#include "Document.h"

namespace peacepipe::compat {

// All text parsers are non-throwing for malformed preset content.  Problems
// are reported in EqDocument::diagnostics; successfully decoded data remains
// available alongside those diagnostics.
EqDocument parseApo(std::string_view text, std::string_view sourceName = {});
EqDocument parseEqualizerApo(std::string_view text,
                             std::string_view sourceName = {});
EqDocument parseAutoEqParametric(std::string_view text,
                                 std::string_view sourceName = {});
EqDocument parseAutoEqGraphic(std::string_view text,
                              std::string_view sourceName = {});
// Chooses AutoEq GraphicEQ when a GraphicEQ command is present, otherwise the
// ParametricEQ reader.
EqDocument parseAutoEq(std::string_view text,
                       std::string_view sourceName = {});
EqDocument parsePeace(std::string_view text, std::string_view sourceName = {});

EqDocument parse(std::string_view text, SourceFormat format,
                 std::string_view sourceName = {});
// Auto-detects Peace INI versus APO/AutoEq text, using sourceName as a hint.
EqDocument parseAuto(std::string_view text, std::string_view sourceName = {});

SourceFormat detectSourceFormat(std::string_view text,
                                std::string_view sourceName = {});

EqDocument parseFile(const std::filesystem::path& path, SourceFormat format);
EqDocument parseFile(const std::filesystem::path& path);

} // namespace peacepipe::compat

#endif // PEACEPIPE_COMPAT_PARSER_H
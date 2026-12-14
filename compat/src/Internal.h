#ifndef PEACEPIPE_COMPAT_SRC_INTERNAL_H
#define PEACEPIPE_COMPAT_SRC_INTERNAL_H

#include <peacepipe/compat/Document.h>

#include <string>
#include <string_view>

namespace peacepipe::compat::detail {

EqDocument parseApoAs(std::string_view text, std::string_view sourceName,
                      SourceFormat format);
EqDocument parsePeaceAs(std::string_view text, std::string_view sourceName);

} // namespace peacepipe::compat::detail

#endif // PEACEPIPE_COMPAT_SRC_INTERNAL_H
#include "core/Version.h"

#ifndef P3D_VERSION_STRING
#define P3D_VERSION_STRING "0.0.0" // NOLINT(cppcoreguidelines-macro-usage)
#endif

namespace p3d::core {

std::string_view versionString() noexcept
{
    return P3D_VERSION_STRING;
}

} // namespace p3d::core

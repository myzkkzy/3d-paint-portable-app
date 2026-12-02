#include "core/Version.h"

#ifndef PPA3D_VERSION_STRING
#define PPA3D_VERSION_STRING "0.0.0" // NOLINT(cppcoreguidelines-macro-usage)
#endif

namespace ppa3d::core {

std::string_view versionString() noexcept
{
    return PPA3D_VERSION_STRING;
}

} // namespace ppa3d::core

#include "core/PathText.h"

#include <filesystem>
#include <string>

namespace ppa3d::core {

std::string toUtf8(const std::filesystem::path& path)
{
    const std::u8string utf8 = path.u8string();
    return {utf8.begin(), utf8.end()};
}

} // namespace ppa3d::core

#include "render/TestEnvironment.h"

#include "core/Lighting.h"
#include "io/EnvironmentReader.h"

#include <filesystem>
#include <optional>
#include <stdexcept>
#include <utility>

namespace ppa3d::test {

const core::EnvironmentImage& studioEnvironment()
{
    static const core::EnvironmentImage image = [] {
        std::optional<core::EnvironmentImage> loaded = io::readEnvironmentImage(
            std::filesystem::path(PPA3D_ENVIRONMENT_FILE));
        if (!loaded) {
            throw std::runtime_error("Cannot read " PPA3D_ENVIRONMENT_FILE);
        }
        return std::move(*loaded);
    }();
    return image;
}

} // namespace ppa3d::test

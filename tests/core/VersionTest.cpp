#include "core/Version.h"

#include <gtest/gtest.h>

#include <regex>
#include <string>

TEST(Version, IsNotEmpty)
{
    EXPECT_FALSE(ppa3d::core::versionString().empty());
}

TEST(Version, IsSemVer)
{
    // X.Y.Z または X.Y.Z-<接尾辞>（例：1.0.0-rc.1）。リリース Workflow のタグ照合と同じ形式
    static const std::regex pattern(R"(^\d+\.\d+\.\d+(-[0-9A-Za-z]+(\.[0-9A-Za-z]+)*)?$)");
    const std::string version(ppa3d::core::versionString());
    EXPECT_TRUE(std::regex_match(version, pattern)) << version;
}

TEST(Version, AppName)
{
    EXPECT_EQ(ppa3d::core::kAppName, "3D Paint Portable App");
}

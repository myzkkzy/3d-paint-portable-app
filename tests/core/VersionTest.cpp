#include "core/Version.h"

#include <gtest/gtest.h>

TEST(Version, IsNotEmpty)
{
    EXPECT_FALSE(p3d::core::versionString().empty());
}

TEST(Version, AppName)
{
    EXPECT_EQ(p3d::core::kAppName, "Paint3D");
}

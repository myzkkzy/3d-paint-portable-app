#include "core/PathText.h"

#include <gtest/gtest.h>

#include <filesystem>
#include <string>

using ppa3d::core::toUtf8;

TEST(PathTextTest, KeepsCharactersOutsideTheSystemCodePage)
{
    // 日本語とハングルの両方を表せる Windows の言語別の文字コードは無い（UTF-8 の設定を除く）
    const std::u8string text = u8"日本語 한글.spv";
    EXPECT_EQ(toUtf8(std::filesystem::path(text)), std::string(text.begin(), text.end()));
}

TEST(PathTextTest, KeepsAsciiAndEmptyPaths)
{
    EXPECT_EQ(toUtf8("model.glb"), "model.glb");
    EXPECT_EQ(toUtf8({}), "");
}

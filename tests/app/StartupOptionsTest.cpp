// 起動オプション（#101、ADR-062）

#include "app/StartupOptions.h"

#include <gtest/gtest.h>

#include <QString>
#include <QStringList>

namespace {

using ppa3d::app::parseStartupOptions;
using ppa3d::app::StartupOptions;

/// C:/work から C:/apps/3DPPA/3DPPA.exe を arguments で起動したときのオプション
StartupOptions parse(const QStringList& arguments)
{
    return parseStartupOptions(QStringList{QStringLiteral("C:/apps/3DPPA/3DPPA.exe")} + arguments,
                               QStringLiteral("C:/work"));
}

} // namespace

TEST(StartupOptionsTest, NothingGiven)
{
    const StartupOptions options = parse({});
    EXPECT_FALSE(options.gpuIndex.has_value());
    EXPECT_FALSE(options.measureStrokes);
    EXPECT_FALSE(options.gpuMemoryLimitMiB.has_value());
    EXPECT_TRUE(options.files.isEmpty());
}

TEST(StartupOptionsTest, GpuMemoryLimitInMebibytes)
{
    // GPU メモリが少ないときの動きを確かめる（#102、ADR-066）
    const StartupOptions options = parse(
        {QStringLiteral("--gpu-memory-limit"), QStringLiteral("512"), QStringLiteral("robot.glb")});
    ASSERT_TRUE(options.gpuMemoryLimitMiB.has_value());
    EXPECT_EQ(*options.gpuMemoryLimitMiB, 512U);
    EXPECT_EQ(options.files, QStringList{QStringLiteral("C:/work/robot.glb")});

    // 0・数でない値は無視する
    EXPECT_FALSE(parse({QStringLiteral("--gpu-memory-limit=0")}).gpuMemoryLimitMiB.has_value());
    EXPECT_FALSE(parse({QStringLiteral("--gpu-memory-limit=small")}).gpuMemoryLimitMiB.has_value());
}

TEST(StartupOptionsTest, AFileWithOptionsInAnyOrder)
{
    const StartupOptions before = parse(
        {QStringLiteral("--gpu"), QStringLiteral("2"), QStringLiteral("D:/models/robot.glb")});
    ASSERT_TRUE(before.gpuIndex.has_value());
    EXPECT_EQ(*before.gpuIndex, 2U);
    EXPECT_EQ(before.files, QStringList{QStringLiteral("D:/models/robot.glb")});

    const StartupOptions after = parse({QStringLiteral("D:/work/robot.3dppa"),
                                        QStringLiteral("--measure-strokes"),
                                        QStringLiteral("--gpu=0")});
    ASSERT_TRUE(after.gpuIndex.has_value());
    EXPECT_EQ(*after.gpuIndex, 0U);
    EXPECT_TRUE(after.measureStrokes);
    EXPECT_EQ(after.files, QStringList{QStringLiteral("D:/work/robot.3dppa")});
}

TEST(StartupOptionsTest, FilesAreMadeAbsoluteFromTheStartingFolder)
{
    // エクスプローラーは Windows の区切り（\）で渡す。空白・日本語を含むパスも 1 つの引数
    const StartupOptions options = parse({QStringLiteral("models\\robot.obj"),
                                          QStringLiteral("..\\作品 1\\robot.3dppa"),
                                          QStringLiteral("D:\\models\\cube.fbx")});
    EXPECT_EQ(options.files,
              (QStringList{QStringLiteral("C:/work/models/robot.obj"),
                           QStringLiteral("C:/作品 1/robot.3dppa"),
                           QStringLiteral("D:/models/cube.fbx")}));
}

TEST(StartupOptionsTest, UnknownOptionsAndBadValuesAreIgnored)
{
    const StartupOptions options = parse({QStringLiteral("--unknown"),
                                          QStringLiteral("--gpu"),
                                          QStringLiteral("first"),
                                          QStringLiteral("robot.glb")});
    EXPECT_FALSE(options.gpuIndex.has_value());
    EXPECT_EQ(options.files, QStringList{QStringLiteral("C:/work/robot.glb")});
}

TEST(StartupOptionsTest, AFileAfterDoubleDashMayStartWithADash)
{
    const StartupOptions options = parse({QStringLiteral("--"), QStringLiteral("-robot.obj")});
    EXPECT_EQ(options.files, QStringList{QStringLiteral("C:/work/-robot.obj")});
}

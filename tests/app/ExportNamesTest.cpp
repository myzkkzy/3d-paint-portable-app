// 書き出すファイルの名前（#86、ADR-048）

#include "app/ExportNames.h"

#include <gtest/gtest.h>

#include <QString>
#include <QStringList>

using ppa3d::app::exportFilePaths;

TEST(ExportNamesTest, OneMaterialUsesTheChosenName)
{
    EXPECT_EQ(exportFilePaths("C:/out/robot.png", {"Body"}), QStringList{"C:/out/robot.png"});
    EXPECT_EQ(exportFilePaths("C:/out/robot.PNG", {""}), QStringList{"C:/out/robot.PNG"});
    // 拡張子が無い・違うときは足す
    EXPECT_EQ(exportFilePaths("C:/out/robot.v2", {"Body"}), QStringList{"C:/out/robot.v2.png"});
}

TEST(ExportNamesTest, SeveralMaterialsAddTheMaterialName)
{
    const QStringList expected{"C:/out/robot_Body.png", QStringLiteral("C:/out/robot_頭.png")};
    EXPECT_EQ(exportFilePaths("C:/out/robot.png", {"Body", QStringLiteral("頭")}), expected);
    EXPECT_EQ(exportFilePaths("C:/out/robot", {"Body", QStringLiteral("頭")}), expected);
}

TEST(ExportNamesTest, ReplacesCharactersThatFileNamesCannotHave)
{
    const QStringList expected{"out_a_b_c_d.png", "out____.png"};
    EXPECT_EQ(exportFilePaths("out.png", {"a/b\\c:d", "?*\n_"}).first(), expected.first());
    EXPECT_EQ(exportFilePaths("out.png", {"a", "?*|"}).last(), expected.last());
}

TEST(ExportNamesTest, EmptyAndRepeatedNamesStayDistinct)
{
    const QStringList expected{"out_Skin.png",
                               "out_material2.png",
                               "out_skin_2.png",
                               "out_Skin_2_2.png",
                               "out_Skin_3.png"};
    EXPECT_EQ(exportFilePaths("out.png", {"Skin", " ", "skin", "Skin_2", "Skin"}), expected);
}

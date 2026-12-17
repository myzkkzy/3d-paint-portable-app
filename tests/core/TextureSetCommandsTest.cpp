// テクスチャセットの設定のコマンド（#108、ADR-074）：高さから作る法線の強さ

#include "core/TextureSetCommands.h"

#include "core/Command.h"
#include "core/Document.h"
#include "core/NewDocument.h"

#include <gtest/gtest.h>

#include <glm/vec4.hpp>

#include <cstddef>
#include <limits>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace {

using ppa3d::core::clampHeightStrength;
using ppa3d::core::CommandHistory;
using ppa3d::core::CommandType;
using ppa3d::core::Document;
using ppa3d::core::kDefaultHeightStrength;
using ppa3d::core::kMaxHeightStrength;
using ppa3d::core::NewDocumentPlan;
using ppa3d::core::SetHeightStrengthCommand;
using ppa3d::core::TextureResolution;
using ppa3d::core::TextureSet;

constexpr float kStrong = 4.0F;
constexpr float kWeak = 0.5F;
/// 範囲より大きな強さ
constexpr float kTooStrong = kMaxHeightStrength * 2.0F;
/// テクスチャセットの数より大きな番号
constexpr std::size_t kMissingSet = 100;

/// テクスチャセット 2 つの小さなドキュメント（256）
Document makeDocument()
{
    const NewDocumentPlan plan{.resolution = TextureResolution::Size256,
                               .textureSets = {{.materialIndex = 0,
                                                .name = "Body",
                                                .initialBaseColor = glm::vec4(1.0F)},
                                               {.materialIndex = 1,
                                                .name = "Trim",
                                                .initialBaseColor = glm::vec4(1.0F)}}};
    return Document::create(plan, "Layer 1");
}

float strengthOf(const Document& document, std::size_t texture_set)
{
    return document.textureSets().at(texture_set).heightStrength;
}

} // namespace

TEST(TextureSetCommandsTest, ClampsTheHeightStrength)
{
    EXPECT_FLOAT_EQ(clampHeightStrength(kStrong), kStrong);
    EXPECT_FLOAT_EQ(clampHeightStrength(-1.0F), 0.0F);
    EXPECT_FLOAT_EQ(clampHeightStrength(kTooStrong), kMaxHeightStrength);
    EXPECT_FLOAT_EQ(clampHeightStrength(std::numeric_limits<float>::quiet_NaN()),
                    kDefaultHeightStrength);
}

TEST(TextureSetCommandsTest, NewTextureSetsStartWithTheDefaultStrength)
{
    const Document document = makeDocument();
    EXPECT_FLOAT_EQ(strengthOf(document, 0), kDefaultHeightStrength);
    EXPECT_FLOAT_EQ(strengthOf(document, 1), kDefaultHeightStrength);
}

TEST(TextureSetCommandsTest, HeightStrengthChangesOneTextureSetAndIsUndone)
{
    Document document = makeDocument();
    CommandHistory history;

    ASSERT_TRUE(history.execute(std::make_unique<SetHeightStrengthCommand>(1, kStrong), document));
    EXPECT_EQ(history.nextUndo()->type(), CommandType::HeightStrength);
    EXPECT_FLOAT_EQ(strengthOf(document, 1), kStrong);
    EXPECT_FLOAT_EQ(strengthOf(document, 0),
                    kDefaultHeightStrength); // ほかのテクスチャセットは変えない
    // 範囲に収める
    ASSERT_TRUE(
        history.execute(std::make_unique<SetHeightStrengthCommand>(1, kTooStrong), document));
    EXPECT_FLOAT_EQ(strengthOf(document, 1), kMaxHeightStrength);
    // 値が変わらない操作・無いテクスチャセットは履歴に入れない
    EXPECT_FALSE(history.execute(std::make_unique<SetHeightStrengthCommand>(1, kMaxHeightStrength),
                                 document));
    EXPECT_FALSE(
        history.execute(std::make_unique<SetHeightStrengthCommand>(kMissingSet, kWeak), document));
    EXPECT_EQ(history.undoCount(), 2U);

    ASSERT_TRUE(history.undo(document));
    EXPECT_FLOAT_EQ(strengthOf(document, 1), kStrong);
    ASSERT_TRUE(history.undo(document));
    EXPECT_FLOAT_EQ(strengthOf(document, 1), kDefaultHeightStrength);
    ASSERT_TRUE(history.redo(document));
    EXPECT_FLOAT_EQ(strengthOf(document, 1), kStrong);
}

TEST(TextureSetCommandsTest, RestoreClampsTheSavedStrength)
{
    // 保存した値が範囲の外でも、開いたドキュメントの中では範囲に収める
    const Document original = makeDocument();
    std::vector<TextureSet> sets = original.textureSets();
    sets.at(0).heightStrength = kTooStrong;
    sets.at(1).heightStrength = std::numeric_limits<float>::quiet_NaN();
    const std::optional<Document> restored = Document::restore(original.resolution(),
                                                               std::move(sets),
                                                               original.nextLayerId());
    ASSERT_TRUE(restored.has_value());
    if (restored) {
        EXPECT_FLOAT_EQ(strengthOf(*restored, 0), kMaxHeightStrength);
        EXPECT_FLOAT_EQ(strengthOf(*restored, 1), kDefaultHeightStrength);
    }
}

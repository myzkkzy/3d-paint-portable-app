// レイヤーの操作のコマンド（#90、F-11、ADR-054。名前・ロック・並べ替えは #93、ADR-063）

#include "core/LayerCommands.h"

#include "core/Channel.h"
#include "core/Command.h"
#include "core/Document.h"
#include "core/NewDocument.h"

#include <gtest/gtest.h>

#include <glm/vec4.hpp>

#include <cstddef>
#include <memory>
#include <vector>

namespace {

using ppa3d::core::AddLayerCommand;
using ppa3d::core::BlendMode;
using ppa3d::core::Channel;
using ppa3d::core::CommandHistory;
using ppa3d::core::CommandType;
using ppa3d::core::DeleteLayerCommand;
using ppa3d::core::Document;
using ppa3d::core::LayerId;
using ppa3d::core::LayerReleaser;
using ppa3d::core::MoveLayerCommand;
using ppa3d::core::NewDocumentPlan;
using ppa3d::core::RenameLayerCommand;
using ppa3d::core::SetLayerBlendModeCommand;
using ppa3d::core::SetLayerLockedCommand;
using ppa3d::core::SetLayerOpacityCommand;
using ppa3d::core::SetLayerVisibleCommand;
using ppa3d::core::textureBytes;
using ppa3d::core::TextureResolution;
using ppa3d::core::TextureSet;

constexpr float kHalf = 0.5F;
/// テクスチャセットの数より大きな番号
constexpr std::size_t kMissingSet = 100;

/// テクスチャセット 1 つの小さなドキュメント（256）
Document makeDocument()
{
    const NewDocumentPlan plan{.resolution = TextureResolution::Size256,
                               .textureSets = {{.materialIndex = 0,
                                                .name = "Body",
                                                .initialBaseColor = glm::vec4(1.0F)}}};
    return Document::create(plan, "Layer 1");
}

const TextureSet& firstSet(const Document& document)
{
    return document.textureSets().front();
}

/// 最初のテクスチャセットのレイヤーの並び（先頭が一番下）
std::vector<LayerId> layerOrder(const Document& document)
{
    std::vector<LayerId> ids;
    for (const auto& layer : firstSet(document).layers) {
        ids.push_back(layer.id());
    }
    return ids;
}

/// 手放すよう頼まれたレイヤーを覚える
struct ReleaseLog
{
    std::vector<LayerId> released;

    [[nodiscard]] LayerReleaser releaser()
    {
        return [this](LayerId layer) { released.push_back(layer); };
    }
};

} // namespace

TEST(LayerCommandsTest, AddPlacesAboveTheActiveLayerAndUndoRemovesIt)
{
    Document document = makeDocument();
    CommandHistory history;
    const LayerId first = firstSet(document).activeLayer;
    // 一番下に別のレイヤーを置き、塗る対象を一番下にする（足す位置が「塗る対象のすぐ上」と分かるように）
    const LayerId bottom = document.addLayer(0, "Bottom", 0);

    auto command = std::make_unique<AddLayerCommand>(0, "Layer 2", LayerReleaser{});
    const AddLayerCommand* add = command.get();
    ASSERT_TRUE(history.execute(std::move(command), document));
    const LayerId added = add->layer();
    EXPECT_EQ(firstSet(document).layers.size(), 3U);
    EXPECT_EQ(firstSet(document).indexOf(added), 1U); // Bottom のすぐ上
    EXPECT_EQ(firstSet(document).indexOf(first), 2U);
    EXPECT_EQ(firstSet(document).activeLayer, added);
    EXPECT_EQ(history.nextUndo()->type(), CommandType::AddLayer);

    ASSERT_TRUE(history.undo(document));
    EXPECT_EQ(document.findLayer(added), nullptr);
    EXPECT_EQ(firstSet(document).activeLayer, bottom);

    // やり直すと、同じ ID で同じ位置に戻り、塗る対象になる
    ASSERT_TRUE(history.redo(document));
    EXPECT_EQ(firstSet(document).indexOf(added), 1U);
    EXPECT_EQ(firstSet(document).activeLayer, added);
}

TEST(LayerCommandsTest, AddToAMissingTextureSetFails)
{
    Document document = makeDocument();
    CommandHistory history;
    EXPECT_FALSE(
        history.execute(std::make_unique<AddLayerCommand>(kMissingSet, "Layer 2", LayerReleaser{}),
                        document));
    EXPECT_FALSE(history.canUndo());
}

TEST(LayerCommandsTest, DeleteKeepsSettingsAndUndoRestoresThem)
{
    Document document = makeDocument();
    CommandHistory history;
    const LayerId first = firstSet(document).activeLayer;
    const LayerId second = document.addLayer(0, "Layer 2", 1);
    document.findLayer(second)->setOpacity(kHalf);
    document.findLayer(second)->setVisible(false);
    document.findLayer(second)->allocate(Channel::BaseColor);

    ASSERT_TRUE(
        history.execute(std::make_unique<DeleteLayerCommand>(second, LayerReleaser{}), document));
    EXPECT_EQ(document.findLayer(second), nullptr);
    EXPECT_EQ(firstSet(document).activeLayer, first);
    // 消したレイヤーのテクスチャ（256 の RGBA8）を、履歴のメモリに数える
    EXPECT_EQ(history.memoryBytes(), textureBytes(TextureResolution::Size256, 4, false));

    ASSERT_TRUE(history.undo(document));
    const auto* restored = document.findLayer(second);
    ASSERT_NE(restored, nullptr);
    EXPECT_EQ(firstSet(document).indexOf(second), 1U);
    EXPECT_EQ(firstSet(document).activeLayer, second);
    EXPECT_FLOAT_EQ(restored->opacity(), kHalf);
    EXPECT_FALSE(restored->isVisible());
    EXPECT_TRUE(restored->isAllocated(Channel::BaseColor));

    ASSERT_TRUE(history.redo(document));
    EXPECT_EQ(document.findLayer(second), nullptr);
}

TEST(LayerCommandsTest, TheLastLayerIsNotDeleted)
{
    Document document = makeDocument();
    CommandHistory history;
    const LayerId only = firstSet(document).activeLayer;
    EXPECT_FALSE(
        history.execute(std::make_unique<DeleteLayerCommand>(only, LayerReleaser{}), document));
    EXPECT_FALSE(history.execute(std::make_unique<DeleteLayerCommand>(LayerId{999}, LayerReleaser{}),
                                 document));
    EXPECT_NE(document.findLayer(only), nullptr);
    EXPECT_FALSE(history.canUndo());
}

TEST(LayerCommandsTest, DeletedLayerIsReleasedOnlyWhenDroppedWhileDeleted)
{
    Document document = makeDocument();
    ReleaseLog log;
    const LayerId second = document.addLayer(0, "Layer 2", 1);
    const LayerId third = document.addLayer(0, "Layer 3", 2);
    {
        CommandHistory history;
        ASSERT_TRUE(history.execute(std::make_unique<DeleteLayerCommand>(second, log.releaser()),
                                    document));
        ASSERT_TRUE(
            history.execute(std::make_unique<DeleteLayerCommand>(third, log.releaser()), document));
        // 取り消したレイヤー（third）はドキュメントにあるので、捨てても手放さない
        ASSERT_TRUE(history.undo(document));
        EXPECT_TRUE(log.released.empty());
    }
    // 消したまま捨てた second だけを手放す
    EXPECT_EQ(log.released, std::vector<LayerId>{second});
    EXPECT_NE(document.findLayer(third), nullptr);
}

TEST(LayerCommandsTest, AddedLayerIsReleasedOnlyWhenDroppedWhileUndone)
{
    Document document = makeDocument();
    ReleaseLog log;
    LayerId kept{};
    LayerId undone{};
    {
        CommandHistory history;
        auto first = std::make_unique<AddLayerCommand>(0, "Layer 2", log.releaser());
        const AddLayerCommand* first_add = first.get();
        ASSERT_TRUE(history.execute(std::move(first), document));
        kept = first_add->layer();
        auto second = std::make_unique<AddLayerCommand>(0, "Layer 3", log.releaser());
        const AddLayerCommand* second_add = second.get();
        ASSERT_TRUE(history.execute(std::move(second), document));
        undone = second_add->layer();
        ASSERT_TRUE(history.undo(document));
        // やり直しの履歴は、新しい操作で捨てられる。取り消して外したレイヤーを手放す
        ASSERT_TRUE(
            history.execute(std::make_unique<SetLayerVisibleCommand>(kept, false), document));
        EXPECT_EQ(log.released, std::vector<LayerId>{undone});
    }
    // ドキュメントにあるレイヤー（kept）は手放さない
    EXPECT_EQ(log.released, std::vector<LayerId>{undone});
    EXPECT_NE(document.findLayer(kept), nullptr);
}

TEST(LayerCommandsTest, OpacityIsClampedAndUndone)
{
    Document document = makeDocument();
    CommandHistory history;
    const LayerId layer = firstSet(document).activeLayer;

    ASSERT_TRUE(history.execute(std::make_unique<SetLayerOpacityCommand>(layer, kHalf), document));
    EXPECT_FLOAT_EQ(document.findLayer(layer)->opacity(), kHalf);
    EXPECT_EQ(history.nextUndo()->type(), CommandType::LayerOpacity);
    // 0〜1 に収める
    ASSERT_TRUE(history.execute(std::make_unique<SetLayerOpacityCommand>(layer, -1.0F), document));
    EXPECT_FLOAT_EQ(document.findLayer(layer)->opacity(), 0.0F);
    // 値が変わらない操作は履歴に入れない
    EXPECT_FALSE(history.execute(std::make_unique<SetLayerOpacityCommand>(layer, 0.0F), document));
    EXPECT_EQ(history.undoCount(), 2U);

    ASSERT_TRUE(history.undo(document));
    EXPECT_FLOAT_EQ(document.findLayer(layer)->opacity(), kHalf);
    ASSERT_TRUE(history.undo(document));
    EXPECT_FLOAT_EQ(document.findLayer(layer)->opacity(), 1.0F);
    ASSERT_TRUE(history.redo(document));
    EXPECT_FLOAT_EQ(document.findLayer(layer)->opacity(), kHalf);
    // 無いレイヤーは変えられない
    EXPECT_FALSE(
        history.execute(std::make_unique<SetLayerOpacityCommand>(LayerId{999}, kHalf), document));
}

TEST(LayerCommandsTest, VisibilityIsToggledAndUndone)
{
    Document document = makeDocument();
    CommandHistory history;
    const LayerId layer = firstSet(document).activeLayer;

    EXPECT_FALSE(history.execute(std::make_unique<SetLayerVisibleCommand>(layer, true), document));
    ASSERT_TRUE(history.execute(std::make_unique<SetLayerVisibleCommand>(layer, false), document));
    EXPECT_FALSE(document.findLayer(layer)->isVisible());
    EXPECT_EQ(history.nextUndo()->type(), CommandType::LayerVisibility);
    ASSERT_TRUE(history.undo(document));
    EXPECT_TRUE(document.findLayer(layer)->isVisible());
    ASSERT_TRUE(history.redo(document));
    EXPECT_FALSE(document.findLayer(layer)->isVisible());
}

TEST(LayerCommandsTest, BlendModeIsChangedAndUndone)
{
    // #92、ADR-056
    Document document = makeDocument();
    CommandHistory history;
    const LayerId layer = firstSet(document).activeLayer;
    EXPECT_EQ(document.findLayer(layer)->blendMode(), BlendMode::Normal);

    EXPECT_FALSE(
        history.execute(std::make_unique<SetLayerBlendModeCommand>(layer, BlendMode::Normal),
                        document));
    EXPECT_FALSE(history.execute(std::make_unique<SetLayerBlendModeCommand>(LayerId{kMissingSet},
                                                                            BlendMode::Add),
                                 document));
    ASSERT_TRUE(
        history.execute(std::make_unique<SetLayerBlendModeCommand>(layer, BlendMode::Multiply),
                        document));
    ASSERT_TRUE(
        history.execute(std::make_unique<SetLayerBlendModeCommand>(layer, BlendMode::Overlay),
                        document));
    EXPECT_EQ(history.nextUndo()->type(), CommandType::LayerBlendMode);
    ASSERT_TRUE(history.undo(document));
    EXPECT_EQ(document.findLayer(layer)->blendMode(), BlendMode::Multiply);
    ASSERT_TRUE(history.undo(document));
    EXPECT_EQ(document.findLayer(layer)->blendMode(), BlendMode::Normal);
    ASSERT_TRUE(history.redo(document));
    EXPECT_EQ(document.findLayer(layer)->blendMode(), BlendMode::Multiply);
}

TEST(LayerCommandsTest, UndoingInOrderRestoresAddDeleteAndSettings)
{
    // 足す → 設定を変える → 消す、を順に戻すと、最初の状態に戻る（レイヤーを ID で指すので崩れない）
    Document document = makeDocument();
    CommandHistory history;
    const LayerId first = firstSet(document).activeLayer;
    auto add = std::make_unique<AddLayerCommand>(0, "Layer 2", LayerReleaser{});
    const AddLayerCommand* add_command = add.get();
    ASSERT_TRUE(history.execute(std::move(add), document));
    const LayerId added = add_command->layer();
    ASSERT_TRUE(history.execute(std::make_unique<SetLayerOpacityCommand>(added, kHalf), document));
    ASSERT_TRUE(
        history.execute(std::make_unique<DeleteLayerCommand>(first, LayerReleaser{}), document));
    EXPECT_EQ(firstSet(document).layers.size(), 1U);

    while (history.undo(document)) {
    }
    ASSERT_EQ(firstSet(document).layers.size(), 1U);
    EXPECT_EQ(firstSet(document).layers.front().id(), first);
    EXPECT_EQ(firstSet(document).activeLayer, first);

    while (history.redo(document)) {
    }
    ASSERT_EQ(firstSet(document).layers.size(), 1U);
    EXPECT_EQ(firstSet(document).layers.front().id(), added);
    EXPECT_FLOAT_EQ(firstSet(document).layers.front().opacity(), kHalf);
    EXPECT_EQ(firstSet(document).activeLayer, added);
}

TEST(LayerCommandsTest, RenameCanBeUndone)
{
    Document document = makeDocument();
    CommandHistory history;
    const LayerId layer = firstSet(document).activeLayer;

    ASSERT_TRUE(history.execute(std::make_unique<RenameLayerCommand>(layer, "Skin"), document));
    EXPECT_EQ(document.findLayer(layer)->name(), "Skin");
    EXPECT_EQ(history.nextUndo()->type(), CommandType::RenameLayer);
    ASSERT_TRUE(history.undo(document));
    EXPECT_EQ(document.findLayer(layer)->name(), "Layer 1");
    ASSERT_TRUE(history.redo(document));
    EXPECT_EQ(document.findLayer(layer)->name(), "Skin");
}

TEST(LayerCommandsTest, RenameIgnoresEmptyAndUnchangedNames)
{
    Document document = makeDocument();
    CommandHistory history;
    const LayerId layer = firstSet(document).activeLayer;

    EXPECT_FALSE(history.execute(std::make_unique<RenameLayerCommand>(layer, ""), document));
    EXPECT_FALSE(history.execute(std::make_unique<RenameLayerCommand>(layer, "Layer 1"), document));
    EXPECT_FALSE(
        history.execute(std::make_unique<RenameLayerCommand>(LayerId{99}, "Skin"), document));
    EXPECT_FALSE(history.canUndo());
    EXPECT_EQ(document.findLayer(layer)->name(), "Layer 1");
}

TEST(LayerCommandsTest, LockCanBeUndoneAndAnUnchangedValueIsIgnored)
{
    Document document = makeDocument();
    CommandHistory history;
    const LayerId layer = firstSet(document).activeLayer;

    EXPECT_FALSE(history.execute(std::make_unique<SetLayerLockedCommand>(layer, false), document));
    ASSERT_TRUE(history.execute(std::make_unique<SetLayerLockedCommand>(layer, true), document));
    EXPECT_TRUE(document.findLayer(layer)->isLocked());
    EXPECT_EQ(history.nextUndo()->type(), CommandType::LayerLock);
    ASSERT_TRUE(history.undo(document));
    EXPECT_FALSE(document.findLayer(layer)->isLocked());
    ASSERT_TRUE(history.redo(document));
    EXPECT_TRUE(document.findLayer(layer)->isLocked());
}

TEST(LayerCommandsTest, MoveKeepsTheOtherLayersInOrder)
{
    Document document = makeDocument();
    CommandHistory history;
    const LayerId first = firstSet(document).activeLayer;
    const LayerId second = document.addLayer(0, "Layer 2", 1);
    const LayerId third = document.addLayer(0, "Layer 3", 2);

    // 一番下を一番上へ（大きすぎる位置は一番上）。塗る対象は変えない
    ASSERT_TRUE(history.execute(std::make_unique<MoveLayerCommand>(first, kMissingSet), document));
    EXPECT_EQ(layerOrder(document), (std::vector<LayerId>{second, third, first}));
    EXPECT_EQ(firstSet(document).activeLayer, third);
    EXPECT_EQ(history.nextUndo()->type(), CommandType::MoveLayer);
    // 一番上を真ん中へ
    ASSERT_TRUE(history.execute(std::make_unique<MoveLayerCommand>(first, 1), document));
    EXPECT_EQ(layerOrder(document), (std::vector<LayerId>{second, first, third}));
}

TEST(LayerCommandsTest, MoveCanBeUndoneAndRedone)
{
    Document document = makeDocument();
    CommandHistory history;
    const LayerId first = firstSet(document).activeLayer;
    const LayerId second = document.addLayer(0, "Layer 2", 1);
    const LayerId third = document.addLayer(0, "Layer 3", 2);
    ASSERT_TRUE(history.execute(std::make_unique<MoveLayerCommand>(first, kMissingSet), document));
    ASSERT_TRUE(history.execute(std::make_unique<MoveLayerCommand>(first, 1), document));

    ASSERT_TRUE(history.undo(document));
    EXPECT_EQ(layerOrder(document), (std::vector<LayerId>{second, third, first}));
    ASSERT_TRUE(history.undo(document));
    EXPECT_EQ(layerOrder(document), (std::vector<LayerId>{first, second, third}));
    ASSERT_TRUE(history.redo(document));
    ASSERT_TRUE(history.redo(document));
    EXPECT_EQ(layerOrder(document), (std::vector<LayerId>{second, first, third}));
}

TEST(LayerCommandsTest, MoveToTheSamePlaceIsIgnored)
{
    Document document = makeDocument();
    CommandHistory history;
    const LayerId first = firstSet(document).activeLayer;
    const LayerId second = document.addLayer(0, "Layer 2", 1);

    EXPECT_FALSE(history.execute(std::make_unique<MoveLayerCommand>(first, 0), document));
    // 一番上で、さらに上へ
    EXPECT_FALSE(history.execute(std::make_unique<MoveLayerCommand>(second, kMissingSet), document));
    EXPECT_FALSE(history.execute(std::make_unique<MoveLayerCommand>(LayerId{99}, 0), document));
    EXPECT_FALSE(history.canUndo());
}

// レイヤーの操作のコマンド（#90、F-11、ADR-054。名前・ロック・並べ替えは #93、ADR-063。複製・結合は #210、ADR-064）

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
using ppa3d::core::canMergeDown;
using ppa3d::core::Channel;
using ppa3d::core::CommandHistory;
using ppa3d::core::CommandType;
using ppa3d::core::DeleteLayerCommand;
using ppa3d::core::Document;
using ppa3d::core::DuplicateLayerCommand;
using ppa3d::core::LayerId;
using ppa3d::core::LayerMerge;
using ppa3d::core::LayerPixelWriter;
using ppa3d::core::LayerReleaser;
using ppa3d::core::MergeLayerDownCommand;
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
constexpr float kQuarter = 0.25F;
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

/// 写す・結合するよう頼まれた画素の操作を覚える
struct WriteLog
{
    struct Copy
    {
        std::size_t textureSet = 0;
        LayerId source{};
        LayerId target{};
    };
    std::vector<Copy> copies;
    std::vector<LayerMerge> merges;

    [[nodiscard]] LayerPixelWriter writer()
    {
        return LayerPixelWriter{.copy =
                                    [this](std::size_t texture_set, LayerId source, LayerId target) {
                                        copies.push_back(Copy{.textureSet = texture_set,
                                                              .source = source,
                                                              .target = target});
                                    },
                                .merge =
                                    [this](const LayerMerge& merge) { merges.push_back(merge); }};
    }
};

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
    // 取り消している間はレイヤーが戻っていて、履歴は何も持たない
    EXPECT_EQ(history.memoryBytes(), 0U);

    ASSERT_TRUE(history.redo(document));
    EXPECT_EQ(document.findLayer(second), nullptr);
    EXPECT_EQ(history.memoryBytes(), textureBytes(TextureResolution::Size256, 4, false));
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

TEST(LayerCommandsTest, DuplicatePlacesACopyAboveAndAsksToCopyThePixels)
{
    Document document = makeDocument();
    CommandHistory history;
    WriteLog writes;
    const LayerId source = firstSet(document).activeLayer;
    const LayerId top = document.addLayer(0, "Top", 1);
    {
        auto& layer = *document.findLayer(source);
        layer.setOpacity(kHalf);
        layer.setBlendMode(BlendMode::Multiply);
        layer.setLocked(true);
        layer.allocate(Channel::BaseColor);
    }

    auto command = std::make_unique<DuplicateLayerCommand>(source,
                                                           "Layer 1 Copy",
                                                           LayerReleaser{},
                                                           writes.writer());
    const DuplicateLayerCommand* duplicate = command.get();
    ASSERT_TRUE(history.execute(std::move(command), document));
    const LayerId copy = duplicate->layer();
    // すぐ上に置き、塗る対象にする。設定と確保済みのチャンネルを写す
    EXPECT_EQ(layerOrder(document), (std::vector<LayerId>{source, copy, top}));
    EXPECT_EQ(firstSet(document).activeLayer, copy);
    const auto& layer = *document.findLayer(copy);
    EXPECT_EQ(layer.name(), "Layer 1 Copy");
    EXPECT_FLOAT_EQ(layer.opacity(), kHalf);
    EXPECT_EQ(layer.blendMode(), BlendMode::Multiply);
    EXPECT_TRUE(layer.isLocked());
    EXPECT_TRUE(layer.isAllocated(Channel::BaseColor));
    EXPECT_EQ(history.nextUndo()->type(), CommandType::DuplicateLayer);
    // 複製している間、新しいレイヤーはドキュメントにあり、履歴は何も持たない
    EXPECT_EQ(history.memoryBytes(), 0U);
    ASSERT_TRUE(history.undo(document));
    // 取り消している間は新しいレイヤーのテクスチャを持つ（ベースカラーは RGBA8）
    EXPECT_EQ(history.memoryBytes(), textureBytes(document.resolution(), 4, false));
    ASSERT_TRUE(history.redo(document));
    ASSERT_EQ(writes.copies.size(), 1U);
    EXPECT_EQ(writes.copies.at(0).textureSet, 0U);
    EXPECT_EQ(writes.copies.at(0).source, source);
    EXPECT_EQ(writes.copies.at(0).target, copy);
}

TEST(LayerCommandsTest, DuplicateCanBeUndoneAndReleasesTheCopyWhenDroppedUndone)
{
    Document document = makeDocument();
    WriteLog writes;
    ReleaseLog log;
    const LayerId source = firstSet(document).activeLayer;
    LayerId copy{};
    {
        CommandHistory history;
        auto command = std::make_unique<DuplicateLayerCommand>(source,
                                                               "Copy",
                                                               log.releaser(),
                                                               writes.writer());
        const DuplicateLayerCommand* duplicate = command.get();
        ASSERT_TRUE(history.execute(std::move(command), document));
        copy = duplicate->layer();
        // 塗っていないレイヤーの画素は写さない
        EXPECT_TRUE(writes.copies.empty());

        ASSERT_TRUE(history.undo(document));
        EXPECT_EQ(layerOrder(document), std::vector<LayerId>{source});
        EXPECT_EQ(firstSet(document).activeLayer, source);
        ASSERT_TRUE(history.redo(document));
        EXPECT_EQ(layerOrder(document), (std::vector<LayerId>{source, copy}));
        EXPECT_EQ(firstSet(document).activeLayer, copy);
        ASSERT_TRUE(history.undo(document));
        EXPECT_TRUE(log.released.empty());
    }
    EXPECT_EQ(log.released, std::vector<LayerId>{copy});
}

TEST(LayerCommandsTest, MergeDownNeedsAVisibleUnlockedLayerBelow)
{
    Document document = makeDocument();
    const LayerId bottom = firstSet(document).activeLayer;
    const LayerId top = document.addLayer(0, "Top", 1);
    EXPECT_FALSE(canMergeDown(document, bottom)); // 一番下
    EXPECT_TRUE(canMergeDown(document, top));
    EXPECT_FALSE(canMergeDown(document, LayerId{99}));

    document.findLayer(bottom)->setVisible(false);
    EXPECT_FALSE(canMergeDown(document, top));
    document.findLayer(bottom)->setVisible(true);
    document.findLayer(top)->setLocked(true);
    EXPECT_FALSE(canMergeDown(document, top));
    document.findLayer(top)->setLocked(false);
    document.findLayer(bottom)->setLocked(true);
    EXPECT_FALSE(canMergeDown(document, top));

    CommandHistory history;
    EXPECT_FALSE(history.execute(std::make_unique<MergeLayerDownCommand>(top,
                                                                         LayerReleaser{},
                                                                         LayerPixelWriter{}),
                                 document));
    EXPECT_FALSE(history.canUndo());
}

TEST(LayerCommandsTest, MergeDownReplacesTheTwoLayersWithANewOne)
{
    Document document = makeDocument();
    CommandHistory history;
    WriteLog writes;
    const LayerId bottom = firstSet(document).activeLayer;
    const LayerId lower = document.addLayer(0, "Lower", 1);
    const LayerId upper = document.addLayer(0, "Upper", 2);
    const LayerId top = document.addLayer(0, "Top", 3);
    {
        auto& layer = *document.findLayer(lower);
        layer.setOpacity(kHalf);
        layer.setBlendMode(BlendMode::Screen);
    }
    {
        auto& layer = *document.findLayer(upper);
        layer.setOpacity(kQuarter);
        layer.setBlendMode(BlendMode::Multiply);
        layer.allocate(Channel::BaseColor);
    }

    auto command = std::make_unique<MergeLayerDownCommand>(upper, LayerReleaser{}, writes.writer());
    const MergeLayerDownCommand* merge = command.get();
    ASSERT_TRUE(history.execute(std::move(command), document));
    const LayerId merged = merge->layer();
    // 下のレイヤーの位置に、下の名前と設定で、新しい ID のレイヤーを置き、塗る対象にする
    EXPECT_EQ(layerOrder(document), (std::vector<LayerId>{bottom, merged, top}));
    EXPECT_EQ(firstSet(document).activeLayer, merged);
    const auto& layer = *document.findLayer(merged);
    EXPECT_EQ(layer.name(), "Lower");
    EXPECT_FLOAT_EQ(layer.opacity(), kHalf);
    EXPECT_EQ(layer.blendMode(), BlendMode::Screen);
    EXPECT_TRUE(layer.isAllocated(Channel::BaseColor));
    EXPECT_EQ(history.nextUndo()->type(), CommandType::MergeLayerDown);
    // 上の不透明度とブレンドモードで重ねるよう頼む
    ASSERT_EQ(writes.merges.size(), 1U);
    EXPECT_EQ(writes.merges.at(0).textureSet, 0U);
    EXPECT_EQ(writes.merges.at(0).lower, lower);
    EXPECT_EQ(writes.merges.at(0).upper, upper);
    EXPECT_EQ(writes.merges.at(0).target, merged);
    EXPECT_FLOAT_EQ(writes.merges.at(0).upperOpacity, kQuarter);
    EXPECT_EQ(writes.merges.at(0).upperBlendMode, BlendMode::Multiply);
}

TEST(LayerCommandsTest, MergeDownKeepsEveryChannelOfBothLayers)
{
    Document document = makeDocument();
    CommandHistory history;
    WriteLog writes;
    const LayerId lower = document.addLayer(0, "Lower", 1);
    const LayerId upper = document.addLayer(0, "Upper", 2);
    {
        auto& layer = *document.findLayer(lower);
        layer.allocate(Channel::Roughness);
        layer.allocate(Channel::Height);
        layer.setEnabled(Channel::Height, false);
    }
    {
        auto& layer = *document.findLayer(upper);
        layer.allocate(Channel::Height); // 下も持つので、有効／無効は下に合わせる
        layer.allocate(Channel::Normal);
        layer.setEnabled(Channel::Normal, false);
    }

    auto command = std::make_unique<MergeLayerDownCommand>(upper, LayerReleaser{}, writes.writer());
    const MergeLayerDownCommand* merge = command.get();
    ASSERT_TRUE(history.execute(std::move(command), document));
    const auto& layer = *document.findLayer(merge->layer());
    // ベースカラーはどちらも持たないので確保しない
    EXPECT_FALSE(layer.isAllocated(Channel::BaseColor));
    EXPECT_FALSE(layer.isAllocated(Channel::Metallic));
    EXPECT_TRUE(layer.isAllocated(Channel::Roughness));
    EXPECT_TRUE(layer.isEnabled(Channel::Roughness));
    EXPECT_TRUE(layer.isAllocated(Channel::Height));
    EXPECT_FALSE(layer.isEnabled(Channel::Height));
    EXPECT_TRUE(layer.isAllocated(Channel::Normal));
    EXPECT_FALSE(layer.isEnabled(Channel::Normal));
    EXPECT_EQ(writes.merges.size(), 1U); // チャンネルは render が確保済みのものから選ぶ
}

TEST(LayerCommandsTest, MergeDownCanBeUndoneAndRedone)
{
    Document document = makeDocument();
    CommandHistory history;
    const LayerId lower = firstSet(document).activeLayer;
    const LayerId upper = document.addLayer(0, "Upper", 1);
    const LayerId top = document.addLayer(0, "Top", 2);
    document.textureSets().at(0).activeLayer = top;
    WriteLog writes;
    auto command = std::make_unique<MergeLayerDownCommand>(upper, LayerReleaser{}, writes.writer());
    const MergeLayerDownCommand* merge = command.get();
    ASSERT_TRUE(history.execute(std::move(command), document));
    const LayerId merged = merge->layer();
    // どちらも塗っていなければ、画素は書かない
    EXPECT_TRUE(writes.merges.empty());
    EXPECT_FALSE(document.findLayer(merged)->isAllocated(Channel::BaseColor));

    ASSERT_TRUE(history.undo(document));
    EXPECT_EQ(layerOrder(document), (std::vector<LayerId>{lower, upper, top}));
    EXPECT_EQ(firstSet(document).activeLayer, top);
    EXPECT_EQ(document.findLayer(upper)->name(), "Upper");
    ASSERT_TRUE(history.redo(document));
    EXPECT_EQ(layerOrder(document), (std::vector<LayerId>{merged, top}));
    EXPECT_EQ(firstSet(document).activeLayer, merged);
}

TEST(LayerCommandsTest, MergeDownReleasesTheLayersThatAreOutWhenDropped)
{
    Document document = makeDocument();
    ReleaseLog log;
    const LayerId lower = firstSet(document).activeLayer;
    const LayerId upper = document.addLayer(0, "Upper", 1);
    {
        // 結合したまま捨てると、元の 2 枚を手放す
        CommandHistory history;
        ASSERT_TRUE(history.execute(std::make_unique<MergeLayerDownCommand>(upper,
                                                                            log.releaser(),
                                                                            LayerPixelWriter{}),
                                    document));
        ASSERT_TRUE(history.undo(document));
        ASSERT_TRUE(history.redo(document));
    }
    EXPECT_EQ(log.released, (std::vector<LayerId>{upper, lower}));

    // 取り消したまま捨てると、新しいレイヤーを手放す
    log.released.clear();
    const LayerId next = document.addLayer(0, "Next", 1);
    LayerId merged{};
    {
        CommandHistory history;
        auto command = std::make_unique<MergeLayerDownCommand>(next,
                                                               log.releaser(),
                                                               LayerPixelWriter{});
        const MergeLayerDownCommand* merge = command.get();
        ASSERT_TRUE(history.execute(std::move(command), document));
        merged = merge->layer();
        ASSERT_TRUE(history.undo(document));
    }
    EXPECT_EQ(log.released, std::vector<LayerId>{merged});
}

// コマンドと Undo の履歴（#78、ADR-010、ADR-040）

#include "core/Command.h"
#include "core/StrokeCommand.h"

#include "core/Channel.h"
#include "core/Document.h"
#include "core/NewDocument.h"

#include <gtest/gtest.h>

#include <glm/vec4.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

using ppa3d::core::Channel;
using ppa3d::core::Command;
using ppa3d::core::CommandHistory;
using ppa3d::core::CommandType;
using ppa3d::core::Document;
using ppa3d::core::Layer;
using ppa3d::core::LayerId;
using ppa3d::core::NewDocumentPlan;
using ppa3d::core::PixelChange;
using ppa3d::core::prepareStrokeLayers;
using ppa3d::core::StrokeCommand;
using ppa3d::core::StrokeLayer;
using ppa3d::core::TextureResolution;

/// ベースカラーだけを塗るストローク
constexpr std::array kBaseColorOnly{Channel::BaseColor};

/// layer に確保してあるチャンネル（kChannels の順）
std::vector<Channel> allocatedChannels(const Layer& layer)
{
    std::vector<Channel> channels;
    for (const Channel channel : ppa3d::core::kChannels) {
        if (layer.isAllocated(channel)) {
            channels.push_back(channel);
        }
    }
    return channels;
}

/// テクスチャセット 1 つの小さなドキュメント
Document makeDocument()
{
    const NewDocumentPlan plan{.resolution = TextureResolution::Size256,
                               .textureSets = {{.materialIndex = 0,
                                                .name = "Body",
                                                .initialBaseColor = glm::vec4(1.0F)}}};
    return Document::create(plan, "Layer 1");
}

/// 塗る対象のレイヤー
Layer& activeLayer(Document& document)
{
    Layer* layer = document.findLayer(document.textureSets().front().activeLayer);
    if (layer == nullptr) {
        throw std::runtime_error("no active layer");
    }
    return *layer;
}

/// 呼ばれた順を記録する
using Log = std::vector<std::string>;

/// 値を 1 つ持ち、実行で after、取り消しで before にするテスト用のコマンド
class SetValueCommand final : public Command
{
public:
    SetValueCommand(int& target, int after, Log& log, bool succeeds = true)
        : m_target(&target)
        , m_before(target)
        , m_after(after)
        , m_log(&log)
        , m_succeeds(succeeds)
    {}

    [[nodiscard]] CommandType type() const noexcept override { return CommandType::Stroke; }

    bool execute(Document& document) override
    {
        if (!m_succeeds) {
            m_log->push_back("fail " + std::to_string(m_after));
            return false;
        }
        redo(document);
        return true;
    }
    void undo(Document& /*document*/) override
    {
        *m_target = m_before;
        m_log->push_back("undo " + std::to_string(m_after));
    }
    void redo(Document& /*document*/) override
    {
        *m_target = m_after;
        m_log->push_back("redo " + std::to_string(m_after));
    }
    [[nodiscard]] std::size_t memoryBytes() const noexcept override
    {
        return static_cast<std::size_t>(m_after);
    }

private:
    int* m_target;
    int m_before;
    int m_after;
    Log* m_log;
    bool m_succeeds;
};

/// 呼ばれた回数を記録する画素の変化
class FakePixelChange final : public PixelChange
{
public:
    FakePixelChange(Log& log, std::size_t bytes)
        : m_log(&log)
        , m_bytes(bytes)
    {}
    void undo() override { m_log->emplace_back("pixels undo"); }
    void redo() override { m_log->emplace_back("pixels redo"); }
    [[nodiscard]] std::size_t memoryBytes() const noexcept override { return m_bytes; }

private:
    Log* m_log;
    std::size_t m_bytes;
};

constexpr int kFirst = 10;
constexpr int kSecond = 20;
constexpr int kThird = 30;
constexpr std::size_t kPixelBytes = 4096;
/// どのレイヤーでもない ID
constexpr LayerId kMissingLayer{999};

/// value を after にするコマンドを実行して入れる
void run(CommandHistory& history, Document& document, int& value, int after, Log& log)
{
    history.execute(std::make_unique<SetValueCommand>(value, after, log), document);
}

} // namespace

TEST(CommandHistoryTest, StartsEmptyAndClean)
{
    Document document = makeDocument();
    CommandHistory history;
    EXPECT_FALSE(history.canUndo());
    EXPECT_FALSE(history.canRedo());
    EXPECT_TRUE(history.isClean());
    EXPECT_EQ(history.nextUndo(), nullptr);
    EXPECT_EQ(history.nextRedo(), nullptr);
    EXPECT_FALSE(history.undo(document));
    EXPECT_FALSE(history.redo(document));
}

TEST(CommandHistoryTest, UndoAndRedoInOrder)
{
    Document document = makeDocument();
    CommandHistory history;
    int value = 0;
    Log log;
    run(history, document, value, kFirst, log);
    run(history, document, value, kSecond, log);
    EXPECT_EQ(value, kSecond);
    EXPECT_EQ(history.undoCount(), 2U);

    EXPECT_TRUE(history.undo(document));
    EXPECT_EQ(value, kFirst);
    EXPECT_TRUE(history.undo(document));
    EXPECT_EQ(value, 0);
    EXPECT_FALSE(history.undo(document));
    EXPECT_EQ(history.redoCount(), 2U);

    EXPECT_TRUE(history.redo(document));
    EXPECT_EQ(value, kFirst);
    EXPECT_TRUE(history.redo(document));
    EXPECT_EQ(value, kSecond);
    EXPECT_FALSE(history.redo(document));

    const Log expected{"redo 10", "redo 20", "undo 20", "undo 10", "redo 10", "redo 20"};
    EXPECT_EQ(log, expected);
}

TEST(CommandHistoryTest, NewCommandDropsRedo)
{
    Document document = makeDocument();
    CommandHistory history;
    int value = 0;
    Log log;
    run(history, document, value, kFirst, log);
    run(history, document, value, kSecond, log);
    history.undo(document);
    run(history, document, value, kThird, log);
    EXPECT_FALSE(history.canRedo());
    EXPECT_EQ(history.undoCount(), 2U);
    history.undo(document);
    EXPECT_EQ(value, kFirst);
}

TEST(CommandHistoryTest, FailedCommandIsNotRecorded)
{
    Document document = makeDocument();
    CommandHistory history;
    int value = 0;
    Log log;
    run(history, document, value, kFirst, log);
    history.undo(document);
    EXPECT_FALSE(
        history.execute(std::make_unique<SetValueCommand>(value, kSecond, log, false), document));
    EXPECT_FALSE(history.execute(nullptr, document));
    // 何も入らず、やり直しの履歴も残る
    EXPECT_EQ(history.undoCount(), 0U);
    EXPECT_TRUE(history.canRedo());
    EXPECT_EQ(value, 0);
}

TEST(CommandHistoryTest, PushDoesNotExecute)
{
    Document document = makeDocument();
    CommandHistory history;
    int value = kFirst; // 操作の途中で、もう反映した
    Log log;
    history.push(std::make_unique<SetValueCommand>(value, kSecond, log));
    EXPECT_TRUE(log.empty());
    EXPECT_TRUE(history.canUndo());
    history.push(nullptr);
    EXPECT_EQ(history.undoCount(), 1U);
}

TEST(CommandHistoryTest, NextCommands)
{
    Document document = makeDocument();
    CommandHistory history;
    int value = 0;
    Log log;
    run(history, document, value, kFirst, log);
    ASSERT_NE(history.nextUndo(), nullptr);
    EXPECT_EQ(history.nextUndo()->type(), CommandType::Stroke);
    EXPECT_EQ(history.nextRedo(), nullptr);
    history.undo(document);
    EXPECT_EQ(history.nextUndo(), nullptr);
    EXPECT_NE(history.nextRedo(), nullptr);
}

TEST(CommandHistoryTest, CleanStateFollowsUndoAndRedo)
{
    Document document = makeDocument();
    CommandHistory history;
    int value = 0;
    Log log;
    run(history, document, value, kFirst, log);
    EXPECT_FALSE(history.isClean());
    history.markClean();
    EXPECT_TRUE(history.isClean());
    run(history, document, value, kSecond, log);
    EXPECT_FALSE(history.isClean());
    history.undo(document);
    EXPECT_TRUE(history.isClean()); // 保存した時点に戻った
    history.undo(document);
    EXPECT_FALSE(history.isClean());
    history.redo(document);
    EXPECT_TRUE(history.isClean());
}

TEST(CommandHistoryTest, CleanStateLostWhenRedoIsDropped)
{
    Document document = makeDocument();
    CommandHistory history;
    int value = 0;
    Log log;
    run(history, document, value, kFirst, log);
    history.markClean();
    history.undo(document);
    run(history, document, value, kSecond, log);
    // 保存した時点（kFirst を実行した後）には、もう戻れない
    EXPECT_FALSE(history.isClean());
    history.undo(document);
    EXPECT_FALSE(history.isClean());
}

TEST(CommandHistoryTest, ClearMakesCleanAndEmpty)
{
    Document document = makeDocument();
    CommandHistory history;
    int value = 0;
    Log log;
    run(history, document, value, kFirst, log);
    history.clear();
    EXPECT_FALSE(history.canUndo());
    EXPECT_TRUE(history.isClean());
    EXPECT_EQ(history.memoryBytes(), 0U);
}

TEST(CommandHistoryTest, MarkUnsavedLastsUntilMarkClean)
{
    // 自動保存から復元したドキュメント（#99）：履歴は空でも未保存
    Document document = makeDocument();
    CommandHistory history;
    history.markUnsaved();
    EXPECT_FALSE(history.isClean());
    int value = 0;
    Log log;
    run(history, document, value, kFirst, log);
    history.undo(document);
    EXPECT_FALSE(history.isClean()); // 取り消しても、保存済みの状態には戻らない
    history.markClean();
    EXPECT_TRUE(history.isClean());
}

TEST(CommandHistoryTest, RevisionCountsEveryChange)
{
    Document document = makeDocument();
    CommandHistory history;
    int value = 0;
    Log log;
    run(history, document, value, kFirst, log);
    history.undo(document);
    history.redo(document); // 同じ状態に戻っても番号は増える
    history.clear();
    EXPECT_EQ(history.revision(), 4U);
}

TEST(CommandHistoryTest, RevisionStaysWhenNothingChanges)
{
    Document document = makeDocument();
    CommandHistory history;
    int value = 0;
    Log log;
    run(history, document, value, kFirst, log);
    const std::uint64_t before = history.revision();
    EXPECT_FALSE(history.redo(document)); // やり直せるものが無い
    history.markClean();                  // 保存しただけ
    history.markUnsaved();
    EXPECT_EQ(history.revision(), before);
}

TEST(CommandHistoryTest, MemoryBytesIsTheSum)
{
    Document document = makeDocument();
    CommandHistory history;
    int value = 0;
    Log log;
    run(history, document, value, kFirst, log);
    run(history, document, value, kSecond, log);
    // 取り消したものも、やり直せる間は数える
    history.undo(document);
    EXPECT_EQ(history.memoryBytes(), static_cast<std::size_t>(kFirst + kSecond));
}

TEST(StrokeCommandTest, UndoReleasesAllocatedChannelsAndRedoRestores)
{
    Document document = makeDocument();
    Layer& layer = activeLayer(document);
    const LayerId layer_id = layer.id();
    Log log;
    // 塗る途中で確保し、塗り終わってから履歴に入れる
    layer.allocate(Channel::BaseColor);
    CommandHistory history;
    history.push(std::make_unique<StrokeCommand>(
        std::vector<StrokeLayer>{{.layer = layer_id, .allocatedChannels = {Channel::BaseColor}}},
        std::make_unique<FakePixelChange>(log, kPixelBytes)));
    EXPECT_EQ(history.memoryBytes(), kPixelBytes);
    ASSERT_NE(history.nextUndo(), nullptr);
    EXPECT_EQ(history.nextUndo()->type(), CommandType::Stroke);

    history.undo(document);
    EXPECT_FALSE(activeLayer(document).isAllocated(Channel::BaseColor));
    history.redo(document);
    EXPECT_TRUE(activeLayer(document).isAllocated(Channel::BaseColor));
    const Log expected{"pixels undo", "pixels redo"};
    EXPECT_EQ(log, expected);
}

TEST(StrokeCommandTest, KeepsChannelsAllocatedBefore)
{
    Document document = makeDocument();
    Layer& layer = activeLayer(document);
    // 前のストロークで確保済み。このストロークは新しく確保していない
    layer.allocate(Channel::BaseColor);
    StrokeCommand stroke({{.layer = layer.id(), .allocatedChannels = {}}}, nullptr);
    stroke.undo(document);
    EXPECT_TRUE(activeLayer(document).isAllocated(Channel::BaseColor));
    EXPECT_EQ(stroke.memoryBytes(), 0U);
}

// 塗る対象のテクスチャセットのレイヤーだけに確保する。ほかのテクスチャセットのレイヤーに確保すると、
// render がテクスチャを作らないまま確保済みになり、保存で読めなくなる（#94 の後の不具合）
TEST(StrokeCommandTest, PrepareAllocatesOnlyTheTargetTextureSet)
{
    const NewDocumentPlan plan{.resolution = TextureResolution::Size256,
                               .textureSets = {{.materialIndex = 0,
                                                .name = "Body",
                                                .initialBaseColor = glm::vec4(1.0F)},
                                               {.materialIndex = 1,
                                                .name = "Head",
                                                .initialBaseColor = glm::vec4(1.0F)}}};
    Document document = Document::create(plan, "Layer 1");
    ASSERT_TRUE(document.setActiveTextureSet(1));
    const LayerId body = document.textureSets().at(0).activeLayer;
    const LayerId head = document.textureSets().at(1).activeLayer;

    const std::vector<StrokeLayer> first = prepareStrokeLayers(document, kBaseColorOnly);
    ASSERT_EQ(first.size(), 1U);
    EXPECT_EQ(first.at(0).layer, head);
    EXPECT_EQ(first.at(0).allocatedChannels, std::vector<Channel>{Channel::BaseColor});
    EXPECT_TRUE(document.findLayer(head)->isAllocated(Channel::BaseColor));
    EXPECT_FALSE(document.findLayer(body)->isAllocated(Channel::BaseColor));

    // 2 回目は確保済みなので、新しく確保したチャンネルは無い
    const std::vector<StrokeLayer> second = prepareStrokeLayers(document, kBaseColorOnly);
    ASSERT_EQ(second.size(), 1U);
    EXPECT_TRUE(second.at(0).allocatedChannels.empty());
}

TEST(StrokeCommandTest, PrepareAllocatesOnlyTheSelectedChannels)
{
    Document document = makeDocument();
    const LayerId layer = activeLayer(document).id();
    constexpr std::array kSelected{Channel::Roughness, Channel::Height};
    const std::vector<StrokeLayer> layers = prepareStrokeLayers(document, kSelected);
    ASSERT_EQ(layers.size(), 1U);
    EXPECT_EQ(layers.at(0).layer, layer);
    EXPECT_EQ(layers.at(0).allocatedChannels,
              (std::vector<Channel>{Channel::Roughness, Channel::Height}));
    EXPECT_EQ(allocatedChannels(activeLayer(document)), layers.at(0).allocatedChannels);

    // 取り消すと、このストロークで確保したチャンネルを手放し、やり直すと確保し直す
    StrokeCommand command(layers, nullptr);
    command.undo(document);
    EXPECT_TRUE(allocatedChannels(activeLayer(document)).empty());
    command.redo(document);
    EXPECT_EQ(allocatedChannels(activeLayer(document)), layers.at(0).allocatedChannels);
}

TEST(StrokeCommandTest, PrepareWithoutChannelsPaintsNothing)
{
    Document document = makeDocument();
    EXPECT_TRUE(prepareStrokeLayers(document, {}).empty());
    EXPECT_TRUE(allocatedChannels(activeLayer(document)).empty());
}

TEST(StrokeCommandTest, PrepareSkipsALockedLayer)
{
    Document document = makeDocument();
    activeLayer(document).setLocked(true);
    EXPECT_TRUE(prepareStrokeLayers(document, kBaseColorOnly).empty());
    EXPECT_FALSE(activeLayer(document).isAllocated(Channel::BaseColor));
}

TEST(StrokeCommandTest, MultipleChannels)
{
    Document document = makeDocument();
    Layer& layer = activeLayer(document);
    layer.allocate(Channel::BaseColor);
    layer.allocate(Channel::Roughness);
    StrokeCommand stroke({{.layer = layer.id(),
                           .allocatedChannels = {Channel::BaseColor, Channel::Roughness}}},
                         nullptr);
    stroke.undo(document);
    EXPECT_EQ(activeLayer(document).allocatedCount(), 0U);
    stroke.redo(document);
    EXPECT_EQ(activeLayer(document).allocatedCount(), 2U);
}

TEST(StrokeCommandTest, MissingLayerDoesNotCrash)
{
    Document document = makeDocument();
    Log log;
    StrokeCommand stroke({{.layer = kMissingLayer, .allocatedChannels = {Channel::BaseColor}}},
                         std::make_unique<FakePixelChange>(log, kPixelBytes));
    stroke.undo(document);
    stroke.redo(document);
    EXPECT_EQ(activeLayer(document).allocatedCount(), 0U);
}

TEST(StrokeCommandTest, SeveralLayersAreUndoneTogether)
{
    // テクスチャセット 2 つのドキュメント。1 回のストロークで両方の塗る対象のレイヤーを塗る
    const NewDocumentPlan plan{.resolution = TextureResolution::Size256,
                               .textureSets = {{.materialIndex = 0,
                                                .name = "Body",
                                                .initialBaseColor = glm::vec4(1.0F)},
                                               {.materialIndex = 1,
                                                .name = "Head",
                                                .initialBaseColor = glm::vec4(1.0F)}}};
    Document document = Document::create(plan, "Layer 1");
    std::vector<StrokeLayer> layers;
    for (const auto& texture_set : document.textureSets()) {
        Layer* layer = document.findLayer(texture_set.activeLayer);
        ASSERT_NE(layer, nullptr);
        layer->allocate(Channel::BaseColor);
        layers.push_back({.layer = layer->id(), .allocatedChannels = {Channel::BaseColor}});
    }
    Log log;
    StrokeCommand stroke(std::move(layers), std::make_unique<FakePixelChange>(log, kPixelBytes));
    stroke.undo(document);
    for (const auto& texture_set : document.textureSets()) {
        EXPECT_FALSE(document.findLayer(texture_set.activeLayer)->isAllocated(Channel::BaseColor));
    }
    stroke.redo(document);
    for (const auto& texture_set : document.textureSets()) {
        EXPECT_TRUE(document.findLayer(texture_set.activeLayer)->isAllocated(Channel::BaseColor));
    }
    const Log expected{"pixels undo", "pixels redo"};
    EXPECT_EQ(log, expected); // 画素の変化は 1 回ずつ
}

TEST(CommandHistoryTest, DropsOldestCommandsOverTheMemoryLimit)
{
    Document document = makeDocument();
    CommandHistory history;
    EXPECT_EQ(history.memoryLimit(), ppa3d::core::kDefaultHistoryMemoryLimit);
    history.setMemoryLimit(static_cast<std::size_t>(kSecond) + kThird);
    int value = 0;
    Log log;
    run(history, document, value, kFirst, log);
    run(history, document, value, kSecond, log);
    EXPECT_EQ(history.undoCount(), 2U); // 10 + 20 は上限 50 に収まる
    run(history, document, value, kThird, log);
    // 10 + 20 + 30 は上限を超えるので、一番古い 10 を捨てる
    EXPECT_EQ(history.undoCount(), 2U);
    EXPECT_EQ(history.droppedCount(), 1U);
    EXPECT_EQ(history.memoryBytes(), static_cast<std::size_t>(kSecond) + kThird);
    // 残った 2 つは順に取り消せる
    EXPECT_TRUE(history.undo(document));
    EXPECT_EQ(value, kSecond);
    EXPECT_TRUE(history.undo(document));
    EXPECT_EQ(value, kFirst);
    EXPECT_FALSE(history.undo(document));
}

TEST(CommandHistoryTest, KeepsTheLatestCommandEvenIfItIsTooLarge)
{
    Document document = makeDocument();
    CommandHistory history;
    history.setMemoryLimit(static_cast<std::size_t>(kFirst));
    int value = 0;
    Log log;
    run(history, document, value, kFirst, log);
    run(history, document, value, kThird, log);
    EXPECT_EQ(history.undoCount(), 1U);
    EXPECT_EQ(history.memoryBytes(), static_cast<std::size_t>(kThird));
}

TEST(CommandHistoryTest, LoweringTheLimitDropsAtOnce)
{
    Document document = makeDocument();
    CommandHistory history;
    int value = 0;
    Log log;
    run(history, document, value, kFirst, log);
    run(history, document, value, kSecond, log);
    run(history, document, value, kThird, log);
    history.setMemoryLimit(static_cast<std::size_t>(kThird));
    EXPECT_EQ(history.undoCount(), 1U);
    EXPECT_EQ(history.droppedCount(), 2U);
}

TEST(CommandHistoryTest, DroppingKeepsTheCleanMarkWhenStillReachable)
{
    Document document = makeDocument();
    CommandHistory history;
    history.setMemoryLimit(static_cast<std::size_t>(kSecond) + kThird);
    int value = 0;
    Log log;
    run(history, document, value, kFirst, log);
    run(history, document, value, kSecond, log);
    history.markClean(); // 10 と 20 を実行した状態で保存
    run(history, document, value, kThird, log);
    EXPECT_FALSE(history.isClean());
    history.undo(document); // 10 を捨てても、保存した状態（20 の後）には戻れる
    EXPECT_TRUE(history.isClean());

    CommandHistory other;
    other.setMemoryLimit(static_cast<std::size_t>(kSecond) + kThird);
    // 何も実行していない状態が保存済み。10 を捨てると、その状態には戻れない
    run(other, document, value, kFirst, log);
    run(other, document, value, kSecond, log);
    run(other, document, value, kThird, log);
    other.undo(document);
    other.undo(document);
    EXPECT_FALSE(other.isClean());
}

TEST(CommandHistoryTest, ReleasingMemoryDropsRedoThenTheOldest)
{
    // GPU メモリが足りなくなりそうなとき（#102、ADR-066）。やり直しの履歴、次に古いものから捨てる
    Document document = makeDocument();
    CommandHistory history;
    int value = 0;
    Log log;
    run(history, document, value, kFirst, log);
    run(history, document, value, kSecond, log);
    run(history, document, value, kThird, log);
    ASSERT_TRUE(history.undo(document)); // 30 はやり直しの履歴

    // 30 だけで 25 は空く
    constexpr std::size_t kSmall = 25;
    EXPECT_EQ(history.releaseMemory(kSmall), static_cast<std::size_t>(kThird));
    EXPECT_FALSE(history.canRedo());
    EXPECT_EQ(history.undoCount(), 2U);

    // 次は一番古い 10 から
    EXPECT_EQ(history.releaseMemory(1), static_cast<std::size_t>(kFirst));
    EXPECT_EQ(history.undoCount(), 1U);
    EXPECT_EQ(history.droppedCount(), 2U);
    EXPECT_TRUE(history.undo(document)); // 残った 20 は取り消せる
    EXPECT_EQ(value, kFirst);
    EXPECT_TRUE(history.redo(document));

    // 足りなければすべて捨てる
    EXPECT_EQ(history.releaseMemory(std::size_t{1} << 20U), static_cast<std::size_t>(kSecond));
    EXPECT_FALSE(history.canUndo());
    EXPECT_EQ(history.memoryBytes(), 0U);
    EXPECT_EQ(history.releaseMemory(1), 0U);
}

TEST(CommandHistoryTest, ReleasingMemoryForgetsAnUnreachableCleanState)
{
    Document document = makeDocument();
    CommandHistory history;
    int value = 0;
    Log log;
    run(history, document, value, kFirst, log);
    run(history, document, value, kSecond, log);
    history.markClean();
    ASSERT_TRUE(history.undo(document));
    // 保存した状態（20 の後）へのやり直しを捨てると、もう保存済みには戻れない
    EXPECT_EQ(history.releaseMemory(1), static_cast<std::size_t>(kSecond));
    EXPECT_FALSE(history.isClean());
    EXPECT_FALSE(history.canRedo());
}

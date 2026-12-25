// ペイントのドキュメントの構造（#77、ADR-008、ADR-039）

#include "core/Document.h"

#include "core/Channel.h"
#include "core/NewDocument.h"

#include <gtest/gtest.h>

#include <glm/vec4.hpp>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using ppa3d::core::BlendMode;
using ppa3d::core::bytesPerTexel;
using ppa3d::core::Channel;
using ppa3d::core::channelFormat;
using ppa3d::core::ChannelFormat;
using ppa3d::core::channelIndex;
using ppa3d::core::channelName;
using ppa3d::core::defaultChannelValues;
using ppa3d::core::Document;
using ppa3d::core::kChannelCount;
using ppa3d::core::kChannels;
using ppa3d::core::Layer;
using ppa3d::core::LayerId;
using ppa3d::core::NewDocumentPlan;
using ppa3d::core::RemovedLayer;
using ppa3d::core::textureBytes;
using ppa3d::core::TextureResolution;
using ppa3d::core::TextureSet;

constexpr std::string_view kFirstLayer = "Layer 1";
constexpr float kHalf = 0.5F;
/// 1 MiB
constexpr std::uint64_t kMebibyte = std::uint64_t{1024} * 1024;
/// 1 より大きな不透明度
constexpr float kAboveOne = 2.0F;
/// レイヤーの数より大きな位置
constexpr std::size_t kBeyondTop = 100;

/// マテリアル 0 と 2 のテクスチャセットを作る計画（1K）
NewDocumentPlan twoSetPlan()
{
    return NewDocumentPlan{
        .resolution = TextureResolution::Size1K,
        .textureSets = {{.materialIndex = 0, .name = "Body", .initialBaseColor = {1, 0, 0, 1}},
                        {.materialIndex = 2, .name = "Eyes", .initialBaseColor = {0, 0, 1, 1}}},
    };
}

/// id のレイヤー（無ければ例外にしてテストを失敗させる）
Layer& layerOf(Document& document, LayerId layer_id)
{
    Layer* layer = document.findLayer(layer_id);
    if (layer == nullptr) {
        throw std::runtime_error("layer not found");
    }
    return *layer;
}

/// 外したレイヤー（外せなければ例外にしてテストを失敗させる）
RemovedLayer removeOrThrow(Document& document, LayerId layer_id)
{
    std::optional<RemovedLayer> removed = document.removeLayer(layer_id);
    if (!removed) {
        throw std::runtime_error("layer not removed");
    }
    return std::move(*removed);
}

/// レイヤーが 1 枚だけで、それが塗る対象で、どのチャンネルも確保していない（塗るまでメモリを使わない）
testing::AssertionResult hasOneEmptyActiveLayer(const TextureSet& set)
{
    if (set.layers.size() != 1) {
        return testing::AssertionFailure() << set.layers.size() << " layers";
    }
    const Layer& layer = set.layers.front();
    if (set.activeLayer != layer.id()) {
        return testing::AssertionFailure() << "the layer is not active";
    }
    if (layer.allocatedCount() != 0) {
        return testing::AssertionFailure() << layer.allocatedCount() << " channels allocated";
    }
    return testing::AssertionSuccess();
}

} // namespace

TEST(ChannelTest, FormatsFollowAdr012)
{
    EXPECT_EQ(channelFormat(Channel::BaseColor), ChannelFormat::Rgba8Srgb);
    EXPECT_EQ(channelFormat(Channel::Roughness), ChannelFormat::Rg8Unorm);
    EXPECT_EQ(channelFormat(Channel::Metallic), ChannelFormat::Rg8Unorm);
    EXPECT_EQ(channelFormat(Channel::Height), ChannelFormat::Rg16Unorm);
    EXPECT_EQ(channelFormat(Channel::Normal), ChannelFormat::Rgba8Unorm);
    EXPECT_EQ(bytesPerTexel(ChannelFormat::Rgba8Srgb), 4U);
    EXPECT_EQ(bytesPerTexel(ChannelFormat::Rg8Unorm), 2U);
    EXPECT_EQ(bytesPerTexel(ChannelFormat::Rg16Unorm), 4U);
    EXPECT_EQ(bytesPerTexel(ChannelFormat::Rgba8Unorm), 4U);
}

TEST(ChannelTest, ListCoversEveryChannelOnceInOrder)
{
    // kChannels は列挙の順に並び、配列の番号と一致する（チャンネルを足したときの書き忘れを見つける）
    for (std::size_t index = 0; index < kChannelCount; ++index) {
        EXPECT_EQ(channelIndex(kChannels.at(index)), index);
    }
    std::set<std::string_view> names;
    for (const Channel channel : kChannels) {
        names.insert(channelName(channel));
    }
    EXPECT_EQ(names.size(), kChannelCount);
    EXPECT_EQ(channelName(Channel::BaseColor), "baseColor");
}

TEST(ChannelTest, DefaultValues)
{
    const auto values = defaultChannelValues();
    EXPECT_EQ(values.at(channelIndex(Channel::BaseColor)), glm::vec4(1.0F));
    EXPECT_EQ(values.at(channelIndex(Channel::Roughness)).x, kHalf);
    EXPECT_EQ(values.at(channelIndex(Channel::Metallic)).x, 0.0F);
    EXPECT_EQ(values.at(channelIndex(Channel::Height)).x, kHalf);
    // 平らな法線（0〜1 に詰めた (0, 0, 1)）
    EXPECT_EQ(values.at(channelIndex(Channel::Normal)), glm::vec4(kHalf, kHalf, 1.0F, 1.0F));
}

TEST(DocumentTest, CreateMakesOneEmptyLayerPerTextureSet)
{
    const Document document = Document::create(twoSetPlan(), kFirstLayer);
    EXPECT_EQ(document.resolution(), TextureResolution::Size1K);
    ASSERT_EQ(document.textureSets().size(), 2U);
    EXPECT_TRUE(hasOneEmptyActiveLayer(document.textureSets().at(0)));
    EXPECT_TRUE(hasOneEmptyActiveLayer(document.textureSets().at(1)));
    EXPECT_EQ(document.allocatedTextureBytes(), 0U);
}

TEST(DocumentTest, FirstLayerHasDefaultSettings)
{
    const Document document = Document::create(twoSetPlan(), kFirstLayer);
    const Layer& layer = document.textureSets().at(0).layers.at(0);
    EXPECT_EQ(layer.name(), kFirstLayer);
    EXPECT_FLOAT_EQ(layer.opacity(), 1.0F);
    EXPECT_EQ(layer.blendMode(), BlendMode::Normal);
    EXPECT_TRUE(layer.isVisible());
    EXPECT_FALSE(layer.isLocked());
}

TEST(DocumentTest, BaseColorStartsFromMaterialColor)
{
    const Document document = Document::create(twoSetPlan(), kFirstLayer);
    const TextureSet& body = document.textureSets().at(0);
    const TextureSet& eyes = document.textureSets().at(1);
    EXPECT_EQ(body.materialIndex, 0U);
    EXPECT_EQ(body.name, "Body");
    EXPECT_EQ(body.baseValues.at(channelIndex(Channel::BaseColor)), glm::vec4(1, 0, 0, 1));
    EXPECT_EQ(eyes.materialIndex, 2U);
    EXPECT_EQ(eyes.baseValues.at(channelIndex(Channel::BaseColor)), glm::vec4(0, 0, 1, 1));
    // ベースカラー以外は既定値
    const auto defaults = defaultChannelValues();
    EXPECT_EQ(body.baseValues.at(channelIndex(Channel::Roughness)),
              defaults.at(channelIndex(Channel::Roughness)));
}

TEST(DocumentTest, LayerIdsAreUniqueAcrossTextureSets)
{
    Document document = Document::create(twoSetPlan(), kFirstLayer);
    const LayerId added = document.addLayer(0, "Layer 2", 1);
    std::set<std::uint32_t> ids;
    std::size_t count = 0;
    for (const TextureSet& set : document.textureSets()) {
        for (const Layer& layer : set.layers) {
            ids.insert(static_cast<std::uint32_t>(layer.id()));
            ++count;
        }
    }
    EXPECT_EQ(ids.size(), count);
    EXPECT_EQ(count, 3U);
    // 0 はどのレイヤーでもない
    EXPECT_EQ(ids.count(0U), 0U);
    EXPECT_EQ(layerOf(document, added).name(), "Layer 2");
}

TEST(DocumentTest, AddLayerPlacesAndActivates)
{
    Document document = Document::create(twoSetPlan(), kFirstLayer);
    const LayerId first = document.textureSets().at(0).layers.front().id();
    // 一番下に足す
    const LayerId bottom = document.addLayer(0, "Bottom", 0);
    // 大きすぎる位置は一番上
    const LayerId top = document.addLayer(0, "Top", kBeyondTop);
    const TextureSet& set = document.textureSets().at(0);
    ASSERT_EQ(set.layers.size(), 3U);
    EXPECT_EQ(set.indexOf(bottom), 0U);
    EXPECT_EQ(set.indexOf(first), 1U);
    EXPECT_EQ(set.indexOf(top), 2U);
    EXPECT_EQ(set.activeLayer, top);
    // ほかのテクスチャセットは変わらない
    EXPECT_EQ(document.textureSets().at(1).layers.size(), 1U);
}

TEST(DocumentTest, RemoveLayerActivatesTheLayerBelow)
{
    Document document = Document::create(twoSetPlan(), kFirstLayer);
    const LayerId first = document.textureSets().at(0).layers.front().id();
    const LayerId second = document.addLayer(0, "Layer 2", kBeyondTop);
    const LayerId third = document.addLayer(0, "Layer 3", kBeyondTop);
    layerOf(document, second).setOpacity(kHalf);

    // 塗る対象（一番上）を外すと、すぐ下が塗る対象になる
    const RemovedLayer removed_third = removeOrThrow(document, third);
    EXPECT_EQ(removed_third.textureSet, 0U);
    EXPECT_EQ(removed_third.position, 2U);
    EXPECT_EQ(document.textureSets().at(0).activeLayer, second);

    // 塗る対象でないレイヤーを外しても、塗る対象は変わらない。設定は外したレイヤーに残る
    const RemovedLayer removed_second = removeOrThrow(document, second);
    EXPECT_EQ(removed_second.position, 1U);
    EXPECT_FLOAT_EQ(removed_second.layer.opacity(), kHalf);
    EXPECT_EQ(document.findLayer(second), nullptr);
    EXPECT_EQ(document.textureSets().at(0).activeLayer, first);

    // 無いレイヤーは外せない
    EXPECT_FALSE(document.removeLayer(second).has_value());
}

TEST(DocumentTest, RemovingTheBottomActiveLayerActivatesTheLayerAbove)
{
    Document document = Document::create(twoSetPlan(), kFirstLayer);
    const LayerId bottom = document.addLayer(0, "Bottom", 0);
    const LayerId first = document.textureSets().at(0).layers.at(1).id();
    ASSERT_TRUE(document.removeLayer(bottom).has_value());
    EXPECT_EQ(document.textureSets().at(0).activeLayer, first);
    // 最後の 1 枚を外すと、塗る対象は無くなる
    ASSERT_TRUE(document.removeLayer(first).has_value());
    EXPECT_EQ(document.textureSets().at(0).activeLayer, LayerId{});
}

TEST(DocumentTest, InsertLayerRestoresTheSameId)
{
    Document document = Document::create(twoSetPlan(), kFirstLayer);
    const LayerId second = document.addLayer(0, "Layer 2", kBeyondTop);
    const RemovedLayer removed = removeOrThrow(document, second);

    // 同じ ID のまま元の位置に戻る。塗る対象は変えない
    const LayerId active = document.textureSets().at(0).activeLayer;
    ASSERT_TRUE(document.insertLayer(removed.textureSet, removed.layer, removed.position));
    EXPECT_EQ(document.textureSets().at(0).indexOf(second), 1U);
    EXPECT_EQ(document.textureSets().at(0).activeLayer, active);
    EXPECT_EQ(document.textureSetOf(second), std::optional<std::size_t>{0});

    // 同じ ID が既にある・出していない ID・0・無いテクスチャセットは入れない
    EXPECT_FALSE(document.insertLayer(0, removed.layer, 0));
    EXPECT_FALSE(document.insertLayer(0, Layer(LayerId{999}, "Unknown"), 0));
    EXPECT_FALSE(document.insertLayer(0, Layer(LayerId{}, "Zero"), 0));
    ASSERT_TRUE(document.removeLayer(second).has_value());
    EXPECT_FALSE(document.insertLayer(kBeyondTop, removed.layer, 0));
    EXPECT_EQ(document.textureSets().at(0).layers.size(), 1U);
    // 新しいレイヤーの ID は、外したレイヤーの ID を使い回さない
    EXPECT_NE(document.addLayer(0, "Layer 3", kBeyondTop), second);
}

TEST(DocumentTest, TextureSetOfFindsTheSet)
{
    Document document = Document::create(twoSetPlan(), kFirstLayer);
    const LayerId eyes = document.textureSets().at(1).layers.front().id();
    EXPECT_EQ(document.textureSetOf(eyes), std::optional<std::size_t>{1});
    EXPECT_FALSE(document.textureSetOf(LayerId{999}).has_value());
}

TEST(DocumentTest, FindLayerAndIndexOfMissing)
{
    Document document = Document::create(twoSetPlan(), kFirstLayer);
    constexpr LayerId kMissing{999};
    EXPECT_EQ(document.findLayer(kMissing), nullptr);
    const TextureSet& set = document.textureSets().at(0);
    EXPECT_EQ(set.indexOf(kMissing), set.layers.size());
    const Document& const_document = document;
    EXPECT_NE(const_document.findLayer(set.layers.front().id()), nullptr);
}

TEST(DocumentTest, AllocateOnlyUsedChannels)
{
    Document document = Document::create(twoSetPlan(), kFirstLayer);
    Layer& layer = layerOf(document, document.textureSets().at(0).activeLayer);

    EXPECT_TRUE(layer.allocate(Channel::BaseColor));
    EXPECT_FALSE(layer.allocate(Channel::BaseColor)); // 確保済み
    EXPECT_TRUE(layer.isAllocated(Channel::BaseColor));
    EXPECT_TRUE(layer.isEnabled(Channel::BaseColor));
    EXPECT_FALSE(layer.isAllocated(Channel::Roughness));
    EXPECT_EQ(layer.allocatedCount(), 1U);
    // 1K の RGBA8 は 4MiB
    EXPECT_EQ(document.allocatedTextureBytes(), 4 * kMebibyte);

    // ラフネス（RG8。値と不透明度）を足すと 2MiB 増える
    layer.allocate(Channel::Roughness);
    EXPECT_EQ(document.allocatedTextureBytes(), (4 * kMebibyte) + (2 * kMebibyte));

    layer.release(Channel::BaseColor);
    EXPECT_FALSE(layer.isAllocated(Channel::BaseColor));
    EXPECT_EQ(document.allocatedTextureBytes(), textureBytes(TextureResolution::Size1K, 2, false));
}

TEST(DocumentTest, ChannelCanBeDisabled)
{
    Document document = Document::create(twoSetPlan(), kFirstLayer);
    Layer& layer = layerOf(document, document.textureSets().at(0).activeLayer);
    layer.allocate(Channel::Height);
    layer.setEnabled(Channel::Height, false);
    EXPECT_TRUE(layer.isAllocated(Channel::Height));
    EXPECT_FALSE(layer.isEnabled(Channel::Height));
}

TEST(DocumentTest, OpacityIsClamped)
{
    Layer layer(LayerId{1}, "Layer");
    layer.setOpacity(kHalf);
    EXPECT_FLOAT_EQ(layer.opacity(), kHalf);
    layer.setOpacity(-1.0F);
    EXPECT_FLOAT_EQ(layer.opacity(), 0.0F);
    layer.setOpacity(kAboveOne);
    EXPECT_FLOAT_EQ(layer.opacity(), 1.0F);
    layer.setOpacity(std::nanf(""));
    EXPECT_FLOAT_EQ(layer.opacity(), 1.0F);
}

TEST(DocumentTest, LayerSettings)
{
    Layer layer(LayerId{1}, "Layer");
    layer.setName("Renamed");
    layer.setVisible(false);
    layer.setLocked(true);
    EXPECT_EQ(layer.name(), "Renamed");
    EXPECT_FALSE(layer.isVisible());
    EXPECT_TRUE(layer.isLocked());
}

namespace {

/// restore に渡すテクスチャセット（ID のレイヤーを下から並べ、一番上を塗る対象にする）
ppa3d::core::TextureSet restoredSet(std::uint32_t material, std::initializer_list<std::uint32_t> ids)
{
    ppa3d::core::TextureSet set{.materialIndex = material,
                                .name = "Set " + std::to_string(material),
                                .baseValues = defaultChannelValues(),
                                .layers = {},
                                .activeLayer = {}};
    for (const std::uint32_t layer_id : ids) {
        set.layers.emplace_back(LayerId{layer_id}, "Layer " + std::to_string(layer_id));
        set.activeLayer = LayerId{layer_id};
    }
    return set;
}

/// sets と next_layer_id で作り直せるか
bool canRestore(std::vector<ppa3d::core::TextureSet> sets, std::uint32_t next_layer_id)
{
    return Document::restore(TextureResolution::Size256, std::move(sets), next_layer_id).has_value();
}

/// 保存されていた次のレイヤーの ID
constexpr std::uint32_t kSavedNextId = 7;

/// マテリアル 0（レイヤー 1・4。1 を塗る対象にし、設定を変える）と 2（レイヤー無し）を作り直す
std::optional<Document> restoreTwoSets()
{
    std::vector<ppa3d::core::TextureSet> sets{restoredSet(0, {1, 4}), restoredSet(2, {})};
    sets.at(0).layers.at(0).allocate(Channel::BaseColor);
    sets.at(0).layers.at(0).setEnabled(Channel::BaseColor, false);
    sets.at(0).layers.at(1).setBlendMode(BlendMode::Screen);
    sets.at(0).activeLayer = LayerId{1};
    return Document::restore(TextureResolution::Size1K, std::move(sets), kSavedNextId);
}

} // namespace

TEST(DocumentTest, RestoreKeepsTheSavedStructure)
{
    const std::optional<Document> restored = restoreTwoSets();
    if (!restored) {
        FAIL() << "restored is empty";
    }
    EXPECT_EQ(restored->resolution(), TextureResolution::Size1K);
    EXPECT_EQ(restored->nextLayerId(), kSavedNextId);
    ASSERT_EQ(restored->textureSets().size(), 2U);
    EXPECT_EQ(restored->textureSets().at(1).materialIndex, 2U);
    EXPECT_TRUE(restored->textureSets().at(1).layers.empty());
    EXPECT_EQ(restored->textureSets().at(0).activeLayer, LayerId{1});
}

TEST(DocumentTest, RestoreKeepsTheLayerSettings)
{
    const std::optional<Document> restored = restoreTwoSets();
    if (!restored) {
        FAIL() << "restored is empty";
    }
    const Layer* bottom = restored->findLayer(LayerId{1});
    const Layer* top = restored->findLayer(LayerId{4});
    ASSERT_NE(bottom, nullptr);
    ASSERT_NE(top, nullptr);
    EXPECT_TRUE(bottom->isAllocated(Channel::BaseColor));
    EXPECT_FALSE(bottom->isEnabled(Channel::BaseColor));
    EXPECT_EQ(top->blendMode(), BlendMode::Screen);
}

TEST(DocumentTest, RestoredDocumentDoesNotReuseIds)
{
    std::optional<Document> restored = Document::restore(TextureResolution::Size256,
                                                         {restoredSet(0, {3})},
                                                         kSavedNextId);
    if (!restored) {
        FAIL() << "restored is empty";
    }
    EXPECT_EQ(restored.value().addLayer(0, "New", 1), LayerId{kSavedNextId});
}

TEST(DocumentTest, RestoreRejectsBrokenLayers)
{
    EXPECT_TRUE(canRestore({restoredSet(0, {1, 2})}, 3));
    EXPECT_FALSE(canRestore({}, 1)); // テクスチャセットが無い
    EXPECT_FALSE(canRestore({restoredSet(0, {1}), restoredSet(0, {2})}, 3)); // マテリアルが重なる
    EXPECT_FALSE(canRestore({restoredSet(0, {1}), restoredSet(1, {1})}, 3)); // ID が重なる
    EXPECT_FALSE(canRestore({restoredSet(0, {0})}, 3));                      // ID が 0
    EXPECT_FALSE(canRestore({restoredSet(0, {1, 2})}, 2));                   // 次の ID が小さい
}

TEST(DocumentTest, ActiveTextureSetStartsAtTheFirstAndStaysInRange)
{
    // 塗る対象のテクスチャセット（#94、ADR-065）
    std::optional<Document> restored = Document::restore(TextureResolution::Size256,
                                                         {restoredSet(0, {1}), restoredSet(1, {2})},
                                                         3);
    ASSERT_TRUE(restored.has_value());
    Document& document = *restored;
    EXPECT_EQ(document.activeTextureSet(), 0U);
    EXPECT_TRUE(document.setActiveTextureSet(1));
    EXPECT_EQ(document.activeTextureSet(), 1U);
    EXPECT_FALSE(document.setActiveTextureSet(2)); // 範囲外は受け付けない
    EXPECT_EQ(document.activeTextureSet(), 1U);
}

TEST(DocumentTest, RestoreChecksTheActiveLayer)
{
    std::vector<ppa3d::core::TextureSet> missing_active{restoredSet(0, {1}), restoredSet(1, {2})};
    missing_active.at(0).activeLayer = LayerId{2}; // 別のテクスチャセットのレイヤー
    EXPECT_FALSE(canRestore(std::move(missing_active), 3));
    std::vector<ppa3d::core::TextureSet> no_active{restoredSet(0, {1})};
    no_active.at(0).activeLayer = LayerId{}; // 「無し」は受け付ける
    EXPECT_TRUE(canRestore(std::move(no_active), 2));
}

TEST(DocumentTest, ModelTexturesGoToALayerBelowTheEmptyOne)
{
    constexpr float kRoughness = 0.75F;
    constexpr float kMetallic = 1.0F;
    NewDocumentPlan plan = twoSetPlan();
    plan.importedLayerName = "Imported";
    plan.textureSets.at(0).importedChannels = {Channel::BaseColor, Channel::Normal};
    plan.textureSets.at(0).initialRoughness = kRoughness;
    plan.textureSets.at(0).initialMetallic = kMetallic;
    const Document document = Document::create(plan, kFirstLayer);

    const TextureSet& textured = document.textureSets().at(0);
    ASSERT_EQ(textured.layers.size(), 2U);
    const Layer& imported = textured.layers.at(0);
    EXPECT_EQ(imported.name(), "Imported");
    EXPECT_EQ(imported.allocatedCount(), 2U);
    EXPECT_TRUE(imported.isAllocated(Channel::BaseColor) && imported.isEnabled(Channel::BaseColor));
    EXPECT_TRUE(imported.isAllocated(Channel::Normal) && imported.isEnabled(Channel::Normal));
    const Layer& paint = textured.layers.at(1);
    EXPECT_EQ(paint.name(), kFirstLayer);
    EXPECT_EQ(paint.allocatedCount(), 0U);
    EXPECT_EQ(textured.activeLayer, paint.id()); // 塗っても、読み込んだテクスチャは変わらない
    EXPECT_FLOAT_EQ(textured.baseValues.at(channelIndex(Channel::Roughness)).x, kRoughness);
    EXPECT_FLOAT_EQ(textured.baseValues.at(channelIndex(Channel::Metallic)).x, kMetallic);

    // テクスチャの無いマテリアルは、今までどおり空のレイヤー 1 枚
    EXPECT_TRUE(hasOneEmptyActiveLayer(document.textureSets().at(1)));
}

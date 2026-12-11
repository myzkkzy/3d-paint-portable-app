// ペイントのドキュメントの構造（#77、ADR-008、ADR-039）

#include "core/Document.h"

#include "core/Channel.h"
#include "core/NewDocument.h"

#include <gtest/gtest.h>

#include <glm/vec4.hpp>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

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
    EXPECT_EQ(channelFormat(Channel::Roughness), ChannelFormat::R8Unorm);
    EXPECT_EQ(channelFormat(Channel::Metallic), ChannelFormat::R8Unorm);
    EXPECT_EQ(channelFormat(Channel::Height), ChannelFormat::R16Unorm);
    EXPECT_EQ(channelFormat(Channel::Normal), ChannelFormat::Rgba8Unorm);
    EXPECT_EQ(bytesPerTexel(ChannelFormat::Rgba8Srgb), 4U);
    EXPECT_EQ(bytesPerTexel(ChannelFormat::R8Unorm), 1U);
    EXPECT_EQ(bytesPerTexel(ChannelFormat::R16Unorm), 2U);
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

    // ラフネス（R8）を足すと 1MiB 増える
    layer.allocate(Channel::Roughness);
    EXPECT_EQ(document.allocatedTextureBytes(), (4 * kMebibyte) + kMebibyte);

    layer.release(Channel::BaseColor);
    EXPECT_FALSE(layer.isAllocated(Channel::BaseColor));
    EXPECT_EQ(document.allocatedTextureBytes(), textureBytes(TextureResolution::Size1K, 1, false));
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

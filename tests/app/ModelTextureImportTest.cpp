// モデルのテクスチャを、新しいドキュメントのレイヤーに読み込む対応（#110、ADR-076）

#include "app/ModelTextureImport.h"

#include "app/ProjectSaver.h"
#include "core/Channel.h"
#include "core/Document.h"
#include "core/Image.h"
#include "core/Mesh.h"
#include "core/NewDocument.h"
#include "core/UvCheck.h"
#include "io/AssimpImporter.h"
#include "io/IImporter.h"
#include "io/ProjectReader.h"

#include <gtest/gtest.h>

#include <cstdint>
#include <filesystem>
#include <optional>
#include <stdexcept>
#include <utility>
#include <vector>

namespace {

using ppa3d::app::LayerImageRef;
using ppa3d::app::ModelTextureImport;
using ppa3d::core::Channel;
using ppa3d::core::SkippedTexture;
using ppa3d::core::SkippedTextureReason;

ppa3d::core::Model texturedQuad()
{
    ppa3d::io::AssimpImporter importer;
    ppa3d::io::ImportResult result = importer.importModel(
        std::filesystem::path(PPA3D_TEST_ASSET_DIR) / "models" / "textured-quad.glb");
    if (!result.model) {
        throw std::runtime_error("cannot import textured-quad.glb");
    }
    return std::move(*result.model);
}

ppa3d::core::Document documentFor(const ppa3d::core::Model& model)
{
    const std::optional<ppa3d::core::NewDocumentPlan> plan
        = ppa3d::core::planNewDocument(model,
                                       ppa3d::core::checkUvs(model.mesh),
                                       ppa3d::core::TextureResolution::Size256);
    if (!plan) {
        throw std::runtime_error("the model is not paintable");
    }
    return ppa3d::core::Document::create(*plan, "Layer 1");
}

/// target の画像を、チャンネルの形式・ドキュメントの大きさで読めるか
bool readsToTheFormat(const ModelTextureImport& textures, const LayerImageRef& target)
{
    ppa3d::core::TextureImage image;
    return textures.read(target.layer, target.channel, image).ok()
           && image.format == ppa3d::core::channelFormat(target.channel)
           && image.width == ppa3d::core::textureSize(ppa3d::core::TextureResolution::Size256);
}

} // namespace

TEST(ModelTextureImportTest, ReadsEveryTextureForTheImportedLayer)
{
    ppa3d::core::Model model = texturedQuad();
    const ppa3d::core::Document document = documentFor(model);
    const ModelTextureImport textures(document, std::move(model));
    const ppa3d::core::LayerId imported = document.textureSets().at(0).layers.at(0).id();

    std::vector<Channel> channels;
    for (const LayerImageRef& target : textures.targets()) {
        EXPECT_EQ(target.layer, imported);
        EXPECT_TRUE(readsToTheFormat(textures, target));
        channels.push_back(target.channel);
    }
    EXPECT_EQ(channels,
              (std::vector<Channel>{Channel::BaseColor,
                                    Channel::Roughness,
                                    Channel::Metallic,
                                    Channel::Normal}));
    EXPECT_TRUE(textures.skippedTextures({}).empty());

    // 対応の無いチャンネルは読めない
    EXPECT_FALSE(readsToTheFormat(textures, {.layer = imported, .channel = Channel::Height}));
}

TEST(ModelTextureImportTest, ListsUnreadableImagesOnce)
{
    ppa3d::core::Model model = texturedQuad();
    const ppa3d::core::Document document = documentFor(model);
    const SkippedTexture missing{.name = "none.png", .reason = SkippedTextureReason::NotFound};
    model.skippedTextures.push_back(missing);
    const ModelTextureImport textures(document, std::move(model));
    const ppa3d::core::LayerId imported = document.textureSets().at(0).layers.at(0).id();
    // ラフネスとメタリックは同じ画像（surface）を使う
    EXPECT_EQ(textures.skippedTextures({{.layer = imported, .channel = Channel::Roughness},
                                        {.layer = imported, .channel = Channel::Metallic}}),
              (std::vector<SkippedTexture>{missing,
                                           {.name = "surface",
                                            .reason = SkippedTextureReason::UnsupportedFormat}}));
}

// プロジェクトファイルの project.json（#96、ADR-057）

#include "io/ProjectJson.h"

#include "core/Channel.h"
#include "core/Document.h"
#include "core/Mesh.h"
#include "core/NewDocument.h"

#include <gtest/gtest.h>

#include <nlohmann/json.hpp>

#include <glm/vec2.hpp>
#include <glm/vec4.hpp>

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>

namespace {

using nlohmann::json;
using ppa3d::core::BlendMode;
using ppa3d::core::Channel;
using ppa3d::core::Document;
using ppa3d::core::LayerId;
using ppa3d::core::NewDocumentPlan;
using ppa3d::core::TextureResolution;
using ppa3d::io::layerImageEntry;
using ppa3d::io::makeProjectJson;
using ppa3d::io::ModelReference;
using ppa3d::io::ProjectDescription;

/// 足したレイヤーの不透明度
constexpr float kOpacity = 0.75F;
/// 2 つ目のテクスチャセットの、高さから作る法線の強さ（#108。既定と違う値）
constexpr float kHeightStrength = 2.5F;

/// UTF-8 の文字列（u8"" は char8_t なので、std::string と比べられるようにする）
std::string utf8(std::u8string_view text)
{
    return {text.begin(), text.end()};
}

/// テクスチャセット 2 つ（2 つ目にレイヤーを足して、設定を変えたもの）
Document makeDocument()
{
    const NewDocumentPlan plan{
        .resolution = TextureResolution::Size1K,
        .textureSets = {{.materialIndex = 0, .name = "Body", .initialBaseColor = glm::vec4(1.0F)},
                        {.materialIndex = 2,
                         .name = "頭",
                         .initialBaseColor = glm::vec4(0.5F, 0.25F, 1.0F, 1.0F)}}};
    Document document = Document::create(plan, "Layer 1");
    const LayerId added = document.addLayer(1, "レイヤー 2", 1);
    ppa3d::core::Layer* layer = document.findLayer(added);
    layer->setOpacity(kOpacity);
    layer->setBlendMode(BlendMode::Overlay);
    layer->setVisible(false);
    layer->setLocked(true);
    layer->allocate(Channel::BaseColor);
    layer->allocate(Channel::Roughness);
    layer->setEnabled(Channel::Roughness, false);
    document.setActiveTextureSet(1); // 1 つ目ではないテクスチャセットに塗る（#94）
    document.textureSets().at(1).heightStrength = kHeightStrength;
    return document;
}

json parse(const Document& document,
           const std::filesystem::path& model,
           const std::filesystem::path& project)
{
    const std::string text = makeProjectJson(
        ProjectDescription{.document = &document,
                           .model = ModelReference{.path = model,
                                                   .vertexCount = 1234,
                                                   .uvBounds = {.min = glm::vec2(-0.5F, 0.0F),
                                                                .max = glm::vec2(1.0F, 2.0F)}},
                           .projectPath = project,
                           .appVersion = "0.6.0"});
    return json::parse(text);
}

} // namespace

TEST(ProjectJsonTest, WritesTheFormatAndTheModel)
{
    const Document document = makeDocument();
    const std::filesystem::path root = std::filesystem::temp_directory_path() / "ppa3d-project";
    const json project = parse(document,
                               root / std::filesystem::path(u8"モデル") / "robot.glb",
                               root / "work" / "robot.3dppa");
    EXPECT_EQ(project.at("format"), "3dppa-project");
    EXPECT_EQ(project.at("formatVersion"), ppa3d::io::kProjectFormatVersion);
    EXPECT_EQ(project.at("app").at("version"), "0.6.0");
    const json& model = project.at("model");
    EXPECT_EQ(model.at("relativePath").get<std::string>(),
              utf8(u8"../モデル/robot.glb")); // 区切りは "/"
    EXPECT_EQ(model.at("absolutePath").get<std::string>(),
              utf8((root / std::filesystem::path(u8"モデル") / "robot.glb").generic_u8string()));
    EXPECT_EQ(model.at("vertexCount"), 1234);
    EXPECT_EQ(model.at("uvBounds"), json::array({-0.5, 0.0, 1.0, 2.0}));
}

TEST(ProjectJsonTest, LeavesOutTheRelativePathOnAnotherDrive)
{
    const Document document = makeDocument();
#ifdef _WIN32
    const json project = parse(document, "Z:/models/robot.glb", "C:/work/robot.3dppa");
    EXPECT_FALSE(project.at("model").contains("relativePath"));
    EXPECT_EQ(project.at("model").at("absolutePath"), "Z:/models/robot.glb");
#else
    GTEST_SKIP() << "Drives exist only on Windows";
#endif
}

TEST(ProjectJsonTest, WritesTheDocumentStructureAndSettings)
{
    const Document document = makeDocument();
    const json project = parse(document, "C:/models/robot.glb", "C:/models/robot.3dppa");
    const json& content = project.at("document");
    EXPECT_EQ(content.at("resolution"), 1024); // enum の番号ではなく画素数
    EXPECT_EQ(content.at("nextLayerId"), document.nextLayerId());
    EXPECT_EQ(content.at("activeTextureSet"), 1);

    const json& sets = content.at("textureSets");
    ASSERT_EQ(sets.size(), 2U);
    EXPECT_EQ(sets[0].at("materialIndex"), 0);
    EXPECT_EQ(sets[0].at("name"), "Body");
    EXPECT_EQ(sets[1].at("materialIndex"), 2);
    EXPECT_EQ(sets[1].at("name").get<std::string>(), utf8(u8"頭"));
    const json& base = sets[1].at("baseValues");
    EXPECT_EQ(base.at("baseColor"), json::array({0.5, 0.25, 1.0, 1.0}));
    EXPECT_EQ(base.at("roughness"), 0.5);
    EXPECT_EQ(base.at("metallic"), 0.0);
    EXPECT_EQ(base.at("height"), 0.5);
    EXPECT_EQ(base.at("normal"), json::array({0.5, 0.5, 1.0}));
    EXPECT_EQ(sets[0].at("heightStrength"), ppa3d::core::kDefaultHeightStrength);
    EXPECT_EQ(sets[1].at("heightStrength"), kHeightStrength);

    const json& layers = sets[1].at("layers");
    ASSERT_EQ(layers.size(), 2U); // 先頭が一番下
    const json& first = layers[0];
    EXPECT_EQ(first.at("name"), "Layer 1");
    EXPECT_EQ(first.at("opacity"), 1.0);
    EXPECT_EQ(first.at("blendMode"), "normal");
    EXPECT_EQ(first.at("visible"), true);
    EXPECT_EQ(first.at("locked"), false);
    EXPECT_TRUE(first.at("channels").empty()); // まだ塗っていない
    const json& second = layers[1];
    EXPECT_EQ(sets[1].at("activeLayer"), second.at("id")); // 足したレイヤーが塗る対象
    EXPECT_EQ(second.at("name").get<std::string>(), utf8(u8"レイヤー 2"));
    EXPECT_EQ(second.at("opacity"), kOpacity);
    EXPECT_EQ(second.at("blendMode"), "overlay");
    EXPECT_EQ(second.at("visible"), false);
    EXPECT_EQ(second.at("locked"), true);
    EXPECT_EQ(second.at("channels"),
              (json{{"baseColor", {{"enabled", true}}}, {"roughness", {{"enabled", false}}}}));
}

TEST(ProjectJsonTest, ReplacesInvalidUtf8InNames)
{
    Document document = makeDocument();
    document.textureSets().at(0).name = "bad\xFFname"; // モデルのマテリアルの名前は UTF-8 とは限らない
    const json project = parse(document, "C:/models/robot.glb", "C:/models/robot.3dppa");
    EXPECT_EQ(project.at("document").at("textureSets")[0].at("name").get<std::string>(),
              "bad\xEF\xBF\xBDname"); // U+FFFD
}

TEST(ProjectJsonTest, NamesEveryBlendModeAndLayerImage)
{
    EXPECT_EQ(ppa3d::io::blendModeName(BlendMode::Normal), "normal");
    EXPECT_EQ(ppa3d::io::blendModeName(BlendMode::Multiply), "multiply");
    EXPECT_EQ(ppa3d::io::blendModeName(BlendMode::Screen), "screen");
    EXPECT_EQ(ppa3d::io::blendModeName(BlendMode::Overlay), "overlay");
    EXPECT_EQ(ppa3d::io::blendModeName(BlendMode::Add), "add");
    EXPECT_EQ(layerImageEntry(LayerId{12}, Channel::BaseColor), "layers/12/baseColor.png");
    EXPECT_EQ(layerImageEntry(LayerId{3}, Channel::Normal), "layers/3/normal.png");
}

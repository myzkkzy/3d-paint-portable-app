// プロジェクトファイル（zip）の読み込み（#97、ADR-057、ADR-058）。ProjectWriter で書いたものを読み直して確かめる

#include "io/ProjectReader.h"

#include "core/Channel.h"
#include "core/Document.h"
#include "core/Image.h"
#include "core/Mesh.h"
#include "core/NewDocument.h"
#include "io/PngWriter.h"
#include "io/ProjectJson.h"
#include "io/ProjectWriter.h"

#include <gtest/gtest.h>

#include <glm/vec2.hpp>
#include <glm/vec4.hpp>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <ios>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace {

using ppa3d::core::BlendMode;
using ppa3d::core::Channel;
using ppa3d::core::Document;
using ppa3d::core::LayerId;
using ppa3d::core::TextureImage;
using ppa3d::core::TextureResolution;
using ppa3d::io::layerImageEntry;
using ppa3d::io::ProjectContents;
using ppa3d::io::ProjectReader;
using ppa3d::io::ProjectReadErrorCode;
using ppa3d::io::ProjectWriter;

/// テストのテクスチャの解像度（小さくして速くする）
constexpr TextureResolution kResolution = TextureResolution::Size256;
/// 隣の値との差（画素ごとに値を変える）
constexpr std::uint8_t kStep = 3;
/// 足したレイヤーの不透明度
constexpr float kOpacity = 0.25F;
/// 2 つ目のテクスチャセットの、高さから作る法線の強さ（#108。既定と違う値）
constexpr float kHeightStrength = 3.5F;
/// 保存したモデルの頂点数
constexpr std::size_t kVertexCount = 4321;
/// PNG ではないデータのバイト数
constexpr std::size_t kJunkBytes = 64;
/// 保存したモデルの UV の範囲
constexpr glm::vec2 kUvMin{-0.5F, 0.0F};
constexpr glm::vec2 kUvMax{1.0F, 2.0F};

/// 画素ごとに値が違う、channel の形式の画像（1 辺は side）
TextureImage makeImage(Channel channel,
                       std::uint8_t first,
                       std::uint32_t side = ppa3d::core::textureSize(kResolution))
{
    TextureImage image{.format = ppa3d::core::channelFormat(channel),
                       .width = side,
                       .height = side,
                       .pixels = {}};
    image.pixels.resize(std::size_t{side} * side * ppa3d::core::bytesPerTexel(image.format));
    std::uint8_t value = first;
    for (std::uint8_t& byte : image.pixels) {
        byte = value;
        value += kStep;
    }
    return image;
}

/// 見出しは正しい（開ける）が、途中で切れていて画素に戻せない RGBA の PNG
std::string truncatedPng()
{
    const TextureImage image = makeImage(Channel::BaseColor, 0);
    std::vector<std::uint8_t> png;
    EXPECT_TRUE(ppa3d::io::encodePng(ppa3d::io::PngSource{.width = image.width,
                                                          .height = image.height,
                                                          .components = 4,
                                                          .pixels = image.pixels,
                                                          .srgb = true},
                                     png)
                    .ok());
    png.resize(png.size() / 2);
    return {png.begin(), png.end()};
}

/// テクスチャセット 2 つ。2 つ目にレイヤーを足し、すべてのチャンネルを確保して設定を変える
Document makeDocument()
{
    const ppa3d::core::NewDocumentPlan plan{
        .resolution = kResolution,
        .textureSets = {{.materialIndex = 0, .name = "Body", .initialBaseColor = glm::vec4(1.0F)},
                        {.materialIndex = 3,
                         .name = "頭",
                         .initialBaseColor = glm::vec4(0.5F, 0.25F, 1.0F, 1.0F)}}};
    Document document = Document::create(plan, "Layer 1");
    document.findLayer(LayerId{1})->allocate(Channel::BaseColor);
    const LayerId added = document.addLayer(1, "レイヤー 2", 1);
    ppa3d::core::Layer* layer = document.findLayer(added);
    layer->setOpacity(kOpacity);
    layer->setBlendMode(BlendMode::Multiply);
    layer->setVisible(false);
    layer->setLocked(true);
    // すべてのチャンネル（RGBA8 sRGB・RG8・RG16・RGBA8。ADR-069）
    for (const Channel channel : ppa3d::core::kChannels) {
        layer->allocate(channel);
    }
    layer->setEnabled(Channel::Roughness, false);
    document.textureSets().at(1).activeLayer = LayerId{2}; // 一番上ではないレイヤーを塗る対象にする
    document.textureSets().at(1).heightStrength = kHeightStrength;
    document.setActiveTextureSet(1); // 1 つ目ではないテクスチャセットに塗る（#94）
    return document;
}

/// 確保済みのチャンネル（テクスチャセット・レイヤー・チャンネルの順）
std::vector<std::pair<LayerId, Channel>> allocatedChannels(const Document& document)
{
    std::vector<std::pair<LayerId, Channel>> channels;
    for (const ppa3d::core::TextureSet& set : document.textureSets()) {
        for (const ppa3d::core::Layer& layer : set.layers) {
            for (const Channel channel : ppa3d::core::kChannels) {
                if (layer.isAllocated(channel)) {
                    channels.emplace_back(layer.id(), channel);
                }
            }
        }
    }
    return channels;
}

/// 保存した画像
struct SavedImage
{
    LayerId layer{};
    Channel channel = Channel::BaseColor;
    TextureImage image;
};

/// document を path に保存する（画像はチャンネルごとに値を変える）。保存した画像を返す
std::vector<SavedImage> save(const Document& document,
                             const std::filesystem::path& path,
                             const std::filesystem::path& model)
{
    const std::string json = ppa3d::io::makeProjectJson(ppa3d::io::ProjectDescription{
        .document = &document,
        .model = ppa3d::io::ModelReference{.path = model,
                                           .vertexCount = kVertexCount,
                                           .uvBounds = {.min = kUvMin, .max = kUvMax}},
        .projectPath = path,
        .appVersion = "0.6.0"});
    std::vector<SavedImage> images;
    ProjectWriter writer(path);
    bool written = writer.open().ok() && writer.addEntry(ppa3d::io::kProjectJsonEntry, json).ok();
    std::uint8_t first = 1;
    for (const auto& [layer, channel] : allocatedChannels(document)) {
        images.push_back(
            SavedImage{.layer = layer, .channel = channel, .image = makeImage(channel, first++)});
        written = written
                  && writer.addImage(layerImageEntry(layer, channel), images.back().image).ok();
    }
    EXPECT_TRUE(written && writer.commit().ok());
    return images;
}

/// 書いたエントリー（名前と中身）
using Entries = std::vector<std::pair<std::string, std::string>>;

/// entries をそのまま zip にして path に書く
void writeZip(const std::filesystem::path& path, const Entries& entries)
{
    ProjectWriter writer(path);
    bool written = writer.open().ok();
    for (const auto& [name, bytes] : entries) {
        written = written && writer.addEntry(name, bytes).ok();
    }
    EXPECT_TRUE(written && writer.commit().ok());
}

/// project.json の最小の中身（document の中は document_body）
std::string minimalJson(std::string_view document_body, int version = 1)
{
    return std::format(R"({{"format":"3dppa-project","formatVersion":{},"document":{{{}}}}})",
                       version,
                       document_body);
}

/// 比べるために、レイヤーのすべての設定を 1 つの文字列にする
std::string describe(const ppa3d::core::Layer& layer)
{
    std::string text = std::format("id {} name {} opacity {} blend {} visible {} locked {}",
                                   static_cast<std::uint32_t>(layer.id()),
                                   layer.name(),
                                   layer.opacity(),
                                   static_cast<int>(layer.blendMode()),
                                   layer.isVisible(),
                                   layer.isLocked());
    for (const Channel channel : ppa3d::core::kChannels) {
        if (layer.isAllocated(channel)) {
            text += std::format(" {} enabled {}",
                                ppa3d::core::channelName(channel),
                                layer.isEnabled(channel));
        }
    }
    return text;
}

/// 比べるために、ドキュメントの構造と設定を 1 つの文字列にする
std::string describe(const Document& document)
{
    std::string text = std::format("resolution {} next {} active set {}\n",
                                   ppa3d::core::textureSize(document.resolution()),
                                   document.nextLayerId(),
                                   document.activeTextureSet());
    for (const ppa3d::core::TextureSet& set : document.textureSets()) {
        text += std::format("set {} name {} active {} height strength {}\n",
                            set.materialIndex,
                            set.name,
                            static_cast<std::uint32_t>(set.activeLayer),
                            set.heightStrength);
        for (const glm::vec4& value : set.baseValues) {
            text += std::format("  base {} {} {} {}\n", value.x, value.y, value.z, value.w);
        }
        for (const ppa3d::core::Layer& layer : set.layers) {
            text += "  " + describe(layer) + "\n";
        }
    }
    return text;
}

class ProjectReaderTest : public ::testing::Test
{
protected:
    void SetUp() override
    {
        // テストは並列に走るので、テストごとに別のフォルダにする
        const std::string test_name = testing::UnitTest::GetInstance()->current_test_info()->name();
        m_folder = std::filesystem::temp_directory_path() / ("ppa3d-reader-" + test_name)
                   / std::filesystem::path(u8"テスト");
        std::filesystem::remove_all(m_folder.parent_path());
        std::filesystem::create_directories(m_folder);
    }
    void TearDown() override
    {
        std::error_code ignored;
        std::filesystem::remove_all(m_folder.parent_path(), ignored);
    }

    [[nodiscard]] const std::filesystem::path& folder() const noexcept { return m_folder; }

    /// path を開き、失敗の理由を返す
    static ProjectReadErrorCode openError(const std::filesystem::path& path)
    {
        ProjectReader reader;
        return reader.open(path).code;
    }

    /// project.json だけの zip を name に書いて開き、失敗の理由を返す
    [[nodiscard]] ProjectReadErrorCode openJson(std::string_view name, const std::string& json) const
    {
        const std::filesystem::path path = m_folder / name;
        writeZip(path, {{"project.json", json}});
        return openError(path);
    }

private:
    std::filesystem::path m_folder;
};

} // namespace

TEST_F(ProjectReaderTest, ReadsBackTheSavedStructure)
{
    const Document document = makeDocument();
    const std::filesystem::path project = folder() / std::filesystem::path(u8"ロボット.3dppa");
    const std::filesystem::path model = folder() / std::filesystem::path(u8"モデル/robot.glb");
    static_cast<void>(save(document, project, model));

    ProjectReader reader;
    ASSERT_TRUE(reader.open(project).ok());
    std::optional<ProjectContents> taken = reader.takeContents();
    if (!taken) {
        FAIL() << "taken is empty";
    }
    EXPECT_FALSE(reader.takeContents().has_value()); // 一度だけ取り出せる
    const ProjectContents& contents = taken.value();
    EXPECT_EQ(contents.formatVersion, ppa3d::io::kProjectFormatVersion);
    EXPECT_EQ(describe(contents.document), describe(document));
    EXPECT_EQ(contents.model.relativePath, std::filesystem::path(u8"モデル/robot.glb"));
    EXPECT_EQ(contents.model.absolutePath, model);
    EXPECT_EQ(contents.model.vertexCount, kVertexCount);
    const ppa3d::core::UvBounds bounds = contents.model.uvBounds.value_or(ppa3d::core::UvBounds{});
    EXPECT_EQ(bounds.min, kUvMin);
    EXPECT_EQ(bounds.max, kUvMax);
}

TEST_F(ProjectReaderTest, ReadsBackTheSavedPixels)
{
    // 画素はテクスチャの形式のまま、値も変わらない（ベースカラー・値と不透明度の 8bit と 16bit・法線）
    const Document document = makeDocument();
    const std::filesystem::path project = folder() / "robot.3dppa";
    const std::vector<SavedImage> images = save(document, project, folder() / "robot.glb");
    ASSERT_EQ(images.size(), 6U); // 1 つ目のレイヤーのベースカラーと、2 つ目の 5 チャンネル
    ProjectReader reader;
    ASSERT_TRUE(reader.open(project).ok());
    for (const SavedImage& saved : images) {
        TextureImage read;
        ASSERT_TRUE(reader.readImage(saved.layer, saved.channel, read).ok());
        EXPECT_EQ(read.format, saved.image.format);
        EXPECT_EQ(read.width, saved.image.width);
        EXPECT_EQ(read.height, saved.image.height);
        EXPECT_EQ(read.pixels, saved.image.pixels) << ppa3d::core::channelName(saved.channel);
    }
}

TEST_F(ProjectReaderTest, LocatesTheModelRelativeToTheProjectFirst)
{
    const std::filesystem::path project = folder() / "work" / "robot.3dppa";
    const std::filesystem::path moved = folder() / "work" / "robot.glb";
    const std::filesystem::path saved = folder() / "old" / "robot.glb";
    std::filesystem::create_directories(moved.parent_path());
    std::filesystem::create_directories(saved.parent_path());
    std::ofstream(moved, std::ios::binary) << "model";
    std::ofstream(saved, std::ios::binary) << "model";

    ppa3d::io::SavedModelReference model{.relativePath = "robot.glb",
                                         .absolutePath = saved,
                                         .vertexCount = 0,
                                         .uvBounds = std::nullopt};
    EXPECT_EQ(ppa3d::io::locateModel(project, model), moved);
    // 相対パスに無ければ、保存したときの絶対パス
    model.relativePath = "../models/robot.glb";
    EXPECT_EQ(ppa3d::io::locateModel(project, model), saved);
    // どちらにも無い
    std::filesystem::remove(saved);
    EXPECT_FALSE(ppa3d::io::locateModel(project, model).has_value());
    model = {};
    EXPECT_FALSE(ppa3d::io::locateModel(project, model).has_value());
}

TEST_F(ProjectReaderTest, RejectsFilesThatAreNotProjects)
{
    EXPECT_EQ(openError(folder() / "missing.3dppa"), ProjectReadErrorCode::OpenFailed);

    const std::filesystem::path text = folder() / "text.3dppa";
    std::ofstream(text, std::ios::binary) << "not a zip";
    EXPECT_EQ(openError(text), ProjectReadErrorCode::NotAProject);

    const std::filesystem::path no_json = folder() / "no-json.3dppa";
    writeZip(no_json, {{"readme.txt", "hello"}});
    EXPECT_EQ(openError(no_json), ProjectReadErrorCode::NotAProject);

    EXPECT_EQ(openJson("other.3dppa", R"({"format":"something-else","formatVersion":1})"),
              ProjectReadErrorCode::NotAProject);
}

TEST_F(ProjectReaderTest, RejectsBrokenAndNewerFormats)
{
    const std::string valid_document = R"("resolution":256,"textureSets":[{"layers":[{"id":1}]}])";
    EXPECT_EQ(openJson("valid.3dppa", minimalJson(valid_document)), ProjectReadErrorCode::None);
    EXPECT_EQ(openJson("broken.3dppa", "{\"format\":"), ProjectReadErrorCode::BrokenJson);
    EXPECT_EQ(openJson("newer.3dppa", minimalJson(valid_document, 2)), ProjectReadErrorCode::TooNew);
    EXPECT_EQ(openJson("no-version.3dppa", R"({"format":"3dppa-project"})"),
              ProjectReadErrorCode::InvalidContent);
    EXPECT_EQ(openJson("no-resolution.3dppa", minimalJson(R"("textureSets":[{}])")),
              ProjectReadErrorCode::InvalidContent);
    EXPECT_EQ(openJson("odd-resolution.3dppa",
                       minimalJson(R"("resolution":300,"textureSets":[{}])")),
              ProjectReadErrorCode::InvalidContent);
}

TEST_F(ProjectReaderTest, RejectsInvalidLayers)
{
    const auto layers = [](std::string_view layers_json, std::string_view extra = {}) {
        return minimalJson(std::format(R"("resolution":256,{}"textureSets":[{{"layers":[{}]}}])",
                                       extra,
                                       layers_json));
    };
    EXPECT_EQ(openJson("wrong-type.3dppa", layers(R"({"id":"1"})")),
              ProjectReadErrorCode::InvalidContent);
    EXPECT_EQ(openJson("negative-id.3dppa", layers(R"({"id":-1})")),
              ProjectReadErrorCode::InvalidContent);
    EXPECT_EQ(openJson("duplicate-id.3dppa", layers(R"({"id":1},{"id":1})")),
              ProjectReadErrorCode::InvalidContent);
    EXPECT_EQ(openJson("small-next-id.3dppa", layers(R"({"id":2})", R"("nextLayerId":2,)")),
              ProjectReadErrorCode::InvalidContent);
}

TEST_F(ProjectReaderTest, UsesDefaultsAndSkipsWhatItDoesNotKnow)
{
    // 無いキーは既定の値、知らないブレンドモードは通常、知らないチャンネル・キーは読み飛ばす
    const std::filesystem::path path = folder() / "defaults.3dppa";
    writeZip(path,
             {{"project.json",
               minimalJson(R"("resolution":256,"future":true,"textureSets":[{"layers":[)"
                           R"({"id":5,"blendMode":"dissolve","channels":{"sparkle":{}}}]}])")}});
    ProjectReader reader;
    ASSERT_TRUE(reader.open(path).ok());
    const std::optional<ProjectContents> taken = reader.takeContents();
    if (!taken) {
        FAIL() << "taken is empty";
    }
    const ProjectContents& contents = taken.value();
    // 同じ中身を、既定の値で直接作ったもの
    constexpr LayerId kLayer{5};
    std::vector<ppa3d::core::TextureSet> sets(1);
    sets.at(0).layers.emplace_back(kLayer, "");
    sets.at(0).activeLayer = kLayer; // 無ければ一番上
    const std::optional<Document> expected = Document::restore(kResolution,
                                                               std::move(sets),
                                                               static_cast<std::uint32_t>(kLayer)
                                                                   + 1); // 使っている ID の次
    if (!expected) {
        FAIL() << "expected is empty";
    }
    EXPECT_EQ(describe(contents.document), describe(expected.value()));
    EXPECT_TRUE(contents.model.absolutePath.empty());
    EXPECT_FALSE(contents.model.uvBounds.has_value());
}

TEST_F(ProjectReaderTest, FallsBackToTheFirstTextureSetWhenTheActiveOneIsMissing)
{
    // 塗る対象のテクスチャセット（#94）が範囲外なら、1 つ目にする（無いときは UsesDefaults... で確かめる）
    const std::filesystem::path path = folder() / "active-set.3dppa";
    writeZip(path,
             {{"project.json",
               minimalJson(R"("resolution":256,"activeTextureSet":5,"textureSets":[)"
                           R"({"materialIndex":0,"layers":[{"id":1}]},)"
                           R"({"materialIndex":1,"layers":[{"id":2}]}])")}});
    ProjectReader reader;
    ASSERT_TRUE(reader.open(path).ok());
    const std::optional<ProjectContents> taken = reader.takeContents();
    if (!taken) {
        FAIL() << "taken is empty";
    }
    EXPECT_EQ(taken.value().document.activeTextureSet(), 0U);
    EXPECT_EQ(openJson("negative-active-set.3dppa",
                       minimalJson(R"("resolution":256,"activeTextureSet":-1,)"
                                   R"("textureSets":[{"layers":[{"id":1}]}])")),
              ProjectReadErrorCode::InvalidContent);
}

TEST_F(ProjectReaderTest, ChecksTheLayerImagesBeforeDecoding)
{
    const std::string json = minimalJson(
        R"("resolution":256,"textureSets":[{"layers":[{"id":1,"channels":{"baseColor":{}}}]}])");
    const std::string entry = layerImageEntry(LayerId{1}, Channel::BaseColor);

    const std::filesystem::path missing = folder() / "missing-image.3dppa";
    writeZip(missing, {{"project.json", json}});
    EXPECT_EQ(openError(missing), ProjectReadErrorCode::MissingImage);

    const std::filesystem::path not_png = folder() / "not-png.3dppa";
    writeZip(not_png, {{"project.json", json}, {entry, std::string(kJunkBytes, 'x')}});
    EXPECT_EQ(openError(not_png), ProjectReadErrorCode::InvalidImage);

    // 大きさが違う（半分の大きさの PNG）
    const std::filesystem::path small = folder() / "small.3dppa";
    {
        ProjectWriter writer(small);
        ASSERT_TRUE(writer.open().ok());
        ASSERT_TRUE(writer.addEntry("project.json", json).ok());
        const std::uint32_t half = ppa3d::core::textureSize(kResolution) / 2;
        ASSERT_TRUE(writer.addImage(entry, makeImage(Channel::BaseColor, 0, half)).ok());
        ASSERT_TRUE(writer.commit().ok());
    }
    EXPECT_EQ(openError(small), ProjectReadErrorCode::InvalidImage);
}

TEST_F(ProjectReaderTest, ReportsAnImageThatCannotBeDecoded)
{
    // 見出しは正しいが、途中で切れた PNG。開くことはできるが、画素に戻せない
    const std::filesystem::path path = folder() / "truncated.3dppa";
    writeZip(path,
             {{"project.json",
               minimalJson(R"("resolution":256,"textureSets":[{"layers":[)"
                           R"({"id":1,"channels":{"baseColor":{}}}]}])")},
              {layerImageEntry(LayerId{1}, Channel::BaseColor), truncatedPng()}});
    ProjectReader reader;
    ASSERT_TRUE(reader.open(path).ok());
    TextureImage image;
    EXPECT_EQ(reader.readImage(LayerId{1}, Channel::BaseColor, image).code,
              ProjectReadErrorCode::InvalidImage);
    // 開いていない
    ProjectReader closed;
    EXPECT_EQ(closed.readImage(LayerId{1}, Channel::BaseColor, image).code,
              ProjectReadErrorCode::OpenFailed);
}

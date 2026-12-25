// プロジェクトを開くときの、レイヤーの画像の読み込みの進行（#97、ADR-058）。GPU の代わりに、送られた画像を覚える関数を使う

#include "app/ProjectLoader.h"
#include "app/ProjectSaver.h"
#include "core/Channel.h"
#include "core/Document.h"
#include "core/Image.h"
#include "core/NewDocument.h"
#include "io/PngWriter.h"
#include "io/ProjectJson.h"
#include "io/ProjectReader.h"
#include "io/ProjectWriter.h"

#include <gtest/gtest.h>

#include <QEventLoop>
#include <QObject>
#include <QTemporaryDir>
#include <QTimer>

#include <glm/vec4.hpp>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace {

using ppa3d::app::LayerImageRef;
using ppa3d::app::LayerUploader;
using ppa3d::app::ProjectLoader;
using ppa3d::core::Channel;
using ppa3d::core::LayerId;
using ppa3d::core::TextureImage;

constexpr int kTimeoutMs = 10000;
constexpr ppa3d::core::TextureResolution kResolution = ppa3d::core::TextureResolution::Size256;

/// 画素がすべて value の、channel の形式の画像
TextureImage filledImage(Channel channel, std::uint8_t value)
{
    const std::uint32_t size = ppa3d::core::textureSize(kResolution);
    TextureImage image{.format = ppa3d::core::channelFormat(channel),
                       .width = size,
                       .height = size,
                       .pixels = {}};
    image.pixels.assign(std::size_t{size} * size * ppa3d::core::bytesPerTexel(image.format), value);
    return image;
}

/// GPU に送られた画像
struct Uploaded
{
    LayerId layer{};
    Channel channel = Channel::BaseColor;
    std::vector<std::uint8_t> pixels;

    bool operator==(const Uploaded&) const = default;
};

/// 送られた画像を uploaded に覚え、accept を返す関数
LayerUploader recordingUploader(std::vector<Uploaded>& uploaded, bool accept = true)
{
    return [&uploaded, accept](LayerId layer, Channel channel, const TextureImage& image) {
        uploaded.push_back(Uploaded{.layer = layer, .channel = channel, .pixels = image.pixels});
        return accept;
    };
}

/// 終わるまでイベントを回す。終わらなければ空
std::optional<ProjectLoader::Outcome> runToEnd(ProjectLoader& loader)
{
    std::optional<ProjectLoader::Outcome> result;
    QEventLoop loop;
    QObject::connect(&loader, &ProjectLoader::finished, &loop, [&](ProjectLoader::Outcome outcome) {
        result = outcome;
        loop.quit();
    });
    QTimer::singleShot(kTimeoutMs, &loop, &QEventLoop::quit);
    loader.start();
    loop.exec();
    return result;
}

/// index 番目（project.json の順）の画像の画素の値
std::uint8_t imageValue(std::size_t index)
{
    constexpr std::size_t kValueStep = 10;
    return static_cast<std::uint8_t>((index + 1) * kValueStep);
}

/// 見出しは正しい（開ける）が、途中で切れていて画素に戻せない、channel の形式の PNG
std::string truncatedPng(Channel channel)
{
    const TextureImage image = filledImage(channel, 0);
    std::vector<std::uint8_t> png;
    EXPECT_TRUE(
        ppa3d::io::encodePng(ppa3d::io::PngSource{.width = image.width,
                                                  .height = image.height,
                                                  .components = static_cast<std::uint32_t>(
                                                      ppa3d::core::bytesPerTexel(image.format)),
                                                  .pixels = image.pixels,
                                                  .srgb = false},
                             png)
            .ok());
    png.resize(png.size() / 2);
    return {png.begin(), png.end()};
}

/// レイヤー 2 枚（1 枚目はベースカラー、2 枚目はベースカラーとラフネス）のプロジェクトを書く。
/// broken なら、2 枚目のラフネスの PNG を途中で切る
void writeProject(const std::filesystem::path& path, bool broken = false)
{
    const ppa3d::core::NewDocumentPlan plan{.resolution = kResolution,
                                            .textureSets = {{.materialIndex = 0,
                                                             .name = "Body",
                                                             .initialBaseColor = glm::vec4(1.0F)}}};
    ppa3d::core::Document document = ppa3d::core::Document::create(plan, "Layer 1");
    document.findLayer(LayerId{1})->allocate(Channel::BaseColor);
    const LayerId second = document.addLayer(0, "Layer 2", 1);
    document.findLayer(second)->allocate(Channel::BaseColor);
    document.findLayer(second)->allocate(Channel::Roughness);
    const std::vector<LayerImageRef> images{{.layer = LayerId{1}, .channel = Channel::BaseColor},
                                            {.layer = second, .channel = Channel::BaseColor},
                                            {.layer = second, .channel = Channel::Roughness}};

    ppa3d::io::ProjectWriter writer(path);
    bool written = writer.open().ok()
                   && writer
                          .addEntry(ppa3d::io::kProjectJsonEntry,
                                    ppa3d::io::makeProjectJson(
                                        ppa3d::io::ProjectDescription{.document = &document,
                                                                      .model = {},
                                                                      .projectPath = path,
                                                                      .appVersion = "0.6.0"}))
                          .ok();
    for (std::size_t i = 0; i < images.size(); ++i) {
        const std::string entry = ppa3d::io::layerImageEntry(images.at(i).layer,
                                                             images.at(i).channel);
        const bool last = i + 1 == images.size();
        written = written
                  && (broken && last
                          ? writer.addEntry(entry, truncatedPng(images.at(i).channel)).ok()
                          : writer.addImage(entry, filledImage(images.at(i).channel, imageValue(i)))
                                .ok());
    }
    EXPECT_TRUE(written && writer.commit().ok());
}

/// path を開いた ProjectReader と、読む画像（project.json の順）
std::pair<std::unique_ptr<ppa3d::io::ProjectReader>, std::vector<LayerImageRef>> openProject(
    const std::filesystem::path& path)
{
    auto reader = std::make_unique<ppa3d::io::ProjectReader>();
    EXPECT_TRUE(reader->open(path).ok());
    std::vector<LayerImageRef> images;
    if (std::optional<ppa3d::io::ProjectContents> contents = reader->takeContents()) {
        for (const ppa3d::core::Layer& layer : contents->document.textureSets().at(0).layers) {
            for (const Channel channel : ppa3d::core::kChannels) {
                if (layer.isAllocated(channel)) {
                    images.push_back(LayerImageRef{.layer = layer.id(), .channel = channel});
                }
            }
        }
    }
    return {std::move(reader), std::move(images)};
}

std::filesystem::path projectPath(const QTemporaryDir& folder)
{
    return {folder.filePath("robot.3dppa").toStdWString()};
}

} // namespace

TEST(ProjectLoaderTest, UploadsEveryLayerImageInOrder)
{
    const QTemporaryDir folder;
    writeProject(projectPath(folder));
    auto [reader, images] = openProject(projectPath(folder));
    ASSERT_EQ(images.size(), 3U);
    std::vector<Uploaded> uploaded;
    ProjectLoader loader(std::move(reader), recordingUploader(uploaded), images);
    std::vector<std::size_t> progress;
    QObject::connect(&loader, &ProjectLoader::progressed, &loader, [&](std::size_t loaded) {
        progress.push_back(loaded);
    });
    EXPECT_EQ(runToEnd(loader), ProjectLoader::Outcome::Loaded);
    EXPECT_EQ(progress, (std::vector<std::size_t>{1, 2, 3}));
    EXPECT_EQ(loader.loadedImages(), 3U);
    std::vector<Uploaded> expected;
    expected.reserve(images.size());
    for (std::size_t i = 0; i < images.size(); ++i) {
        expected.push_back(
            Uploaded{.layer = images.at(i).layer,
                     .channel = images.at(i).channel,
                     .pixels = filledImage(images.at(i).channel, imageValue(i)).pixels});
    }
    EXPECT_TRUE(uploaded == expected); // 画素が大きいので、違っても中身は表示しない
}

TEST(ProjectLoaderTest, StopsAtAnImageThatCannotBeRead)
{
    const QTemporaryDir folder;
    writeProject(projectPath(folder), true);
    auto [reader, images] = openProject(projectPath(folder));
    std::vector<Uploaded> uploaded;
    ProjectLoader loader(std::move(reader), recordingUploader(uploaded), images);
    EXPECT_EQ(runToEnd(loader), ProjectLoader::Outcome::ReadFailed);
    EXPECT_EQ(loader.readError().code, ppa3d::io::ProjectReadErrorCode::InvalidImage);
    EXPECT_EQ(uploaded.size(), 2U); // 壊れた 3 枚目は送らない
}

TEST(ProjectLoaderTest, ReportsAnUploadFailure)
{
    const QTemporaryDir folder;
    writeProject(projectPath(folder));
    auto [reader, images] = openProject(projectPath(folder));
    std::vector<Uploaded> uploaded;
    ProjectLoader loader(std::move(reader), recordingUploader(uploaded, false), images);
    EXPECT_EQ(runToEnd(loader), ProjectLoader::Outcome::UploadFailed);
    EXPECT_EQ(loader.loadedImages(), 0U);
    EXPECT_EQ(uploaded.size(), 1U);
}

TEST(ProjectLoaderTest, CanBeCancelled)
{
    // 1 枚送ったところでやめる
    const QTemporaryDir folder;
    writeProject(projectPath(folder));
    auto [reader, images] = openProject(projectPath(folder));
    std::vector<Uploaded> uploaded;
    ProjectLoader loader(std::move(reader), recordingUploader(uploaded), images);
    QObject::connect(&loader, &ProjectLoader::progressed, &loader, &ProjectLoader::cancel);
    EXPECT_EQ(runToEnd(loader), ProjectLoader::Outcome::Cancelled);
    EXPECT_EQ(loader.loadedImages(), 1U);
    EXPECT_EQ(uploaded.size(), 1U);
}

TEST(ProjectLoaderTest, CanSkipImagesThatCannotBeRead)
{
    // モデルのテクスチャ（#110）：読めない画像は送らずに続け、どれを飛ばしたかを返す
    const std::vector<LayerImageRef> images{{.layer = LayerId{1}, .channel = Channel::BaseColor},
                                            {.layer = LayerId{1}, .channel = Channel::Roughness},
                                            {.layer = LayerId{1}, .channel = Channel::Normal}};
    std::vector<Uploaded> uploaded;
    ProjectLoader loader(
        [](LayerId, Channel channel, TextureImage& image) {
            ppa3d::io::ProjectReadError error;
            if (channel == Channel::Roughness) {
                error.code = ppa3d::io::ProjectReadErrorCode::InvalidImage;
            } else {
                image = filledImage(channel, 1);
            }
            return error;
        },
        recordingUploader(uploaded),
        images,
        ProjectLoader::OnReadError::Skip);
    EXPECT_EQ(runToEnd(loader), ProjectLoader::Outcome::Loaded);
    EXPECT_EQ(loader.loadedImages(), 3U);
    std::vector<Channel> channels;
    channels.reserve(uploaded.size());
    for (const Uploaded& image : uploaded) {
        channels.push_back(image.channel);
    }
    EXPECT_EQ(channels, (std::vector<Channel>{Channel::BaseColor, Channel::Normal}));
    EXPECT_EQ(loader.skippedImages().size(), 1U);
    EXPECT_EQ(loader.skippedImages().at(0).channel, Channel::Roughness);
}

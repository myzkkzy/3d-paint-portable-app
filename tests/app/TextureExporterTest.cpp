// テクスチャの書き出しの進行（#86、ADR-048）。GPU の代わりに、決まった画像を返す関数から書き出す

#include "app/TextureExporter.h"
#include "io/PngWriter.h"
#include "render/PaintTextures.h"
#include "rhi/Types.h"

#include <gtest/gtest.h>

#include <QEventLoop>
#include <QFileInfo>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QTemporaryDir>
#include <QTimer>

#include <cstddef>
#include <new>
#include <optional>
#include <vector>

namespace {

using ppa3d::app::TextureExporter;
using ppa3d::app::TextureReader;
using ppa3d::render::CompositeRead;
using ppa3d::rhi::ReadbackStatus;

constexpr int kTimeoutMs = 10000;

CompositeRead readyImage()
{
    CompositeRead read{.status = ReadbackStatus::Ready, .image = {}};
    read.image.width = 1;
    read.image.height = 1;
    read.image.pixels = {1, 2, 3, 4};
    return read;
}

/// 終わるまでイベントを回す。終わらなければ空
std::optional<TextureExporter::Outcome> runToEnd(TextureExporter& exporter)
{
    std::optional<TextureExporter::Outcome> result;
    QEventLoop loop;
    QObject::connect(&exporter,
                     &TextureExporter::finished,
                     &loop,
                     [&](TextureExporter::Outcome outcome) {
                         result = outcome;
                         loop.quit();
                     });
    QTimer::singleShot(kTimeoutMs, &loop, &QEventLoop::quit);
    exporter.start();
    loop.exec();
    return result;
}

} // namespace

TEST(TextureExporterTest, WaitsForTheGpuAndSavesEveryTexture)
{
    const QTemporaryDir folder;
    const QStringList paths{folder.filePath("a.png"), folder.filePath("b.png")};
    std::vector<std::size_t> polled;
    TextureExporter exporter(TextureReader{.poll =
                                               [&](std::size_t texture_set) {
                                                   polled.push_back(texture_set);
                                                   // 1 回目はまだ終わっていない
                                                   return polled.size() % 2 == 1 ? CompositeRead{}
                                                                                 : readyImage();
                                               },
                                           .cancel = [] {}},
                             paths);
    EXPECT_EQ(runToEnd(exporter), TextureExporter::Outcome::Saved);
    EXPECT_EQ(polled, (std::vector<std::size_t>{0, 0, 1, 1}));
    EXPECT_EQ(exporter.savedCount(), 2);
    EXPECT_TRUE(QFileInfo::exists(paths.at(0)));
    EXPECT_TRUE(QFileInfo::exists(paths.at(1)));
}

TEST(TextureExporterTest, StopsAtTheFirstFileThatCannotBeWritten)
{
    const QTemporaryDir folder;
    const QStringList paths{folder.filePath("a.png"),
                            folder.filePath("missing/b.png"),
                            folder.filePath("c.png")};
    TextureExporter exporter(TextureReader{.poll = [](std::size_t) { return readyImage(); },
                                           .cancel = [] {}},
                             paths);
    EXPECT_EQ(runToEnd(exporter), TextureExporter::Outcome::WriteFailed);
    EXPECT_EQ(exporter.writeError().code, ppa3d::io::ExportErrorCode::CreateFailed);
    EXPECT_EQ(exporter.currentPath(), paths.at(1));
    EXPECT_EQ(exporter.savedCount(), 1);
    EXPECT_FALSE(QFileInfo::exists(paths.at(2)));
}

TEST(TextureExporterTest, ReportsAFailedRead)
{
    const QTemporaryDir folder;
    const QStringList paths{folder.filePath("a.png")};
    TextureExporter failed(TextureReader{.poll =
                                             [](std::size_t) {
                                                 return CompositeRead{.status
                                                                      = ReadbackStatus::Failed,
                                                                      .image = {}};
                                             },
                                         .cancel = [] {}},
                           paths);
    EXPECT_EQ(runToEnd(failed), TextureExporter::Outcome::ReadFailed);

    // 大きな画像のメモリを確保できないときも、例外を外に出さない
    bool released = false;
    TextureExporter throwing(TextureReader{.poll = [](std::size_t) -> CompositeRead {
                                               throw std::bad_alloc();
                                           },
                                           .cancel = [&released] { released = true; }},
                             paths);
    EXPECT_EQ(runToEnd(throwing), TextureExporter::Outcome::ReadFailed);
    EXPECT_TRUE(released);
    EXPECT_FALSE(QFileInfo::exists(paths.at(0)));
}

TEST(TextureExporterTest, CancelKeepsTheFilesAlreadySaved)
{
    const QTemporaryDir folder;
    const QStringList paths{folder.filePath("a.png"), folder.filePath("b.png")};
    bool released = false;
    TextureExporter exporter(TextureReader{.poll = [](std::size_t) { return readyImage(); },
                                           .cancel = [&released] { released = true; }},
                             paths);
    QObject::connect(&exporter, &TextureExporter::progressed, &exporter, &TextureExporter::cancel);
    EXPECT_EQ(runToEnd(exporter), TextureExporter::Outcome::Cancelled);
    EXPECT_TRUE(released); // GPU の読み戻しを残さない
    EXPECT_EQ(exporter.savedCount(), 1);
    EXPECT_TRUE(QFileInfo::exists(paths.at(0)));
    EXPECT_FALSE(QFileInfo::exists(paths.at(1)));
}

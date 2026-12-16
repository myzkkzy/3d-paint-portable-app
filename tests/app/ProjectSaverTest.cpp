// プロジェクトの保存の進行（#96、ADR-057）。GPU の代わりに、決まった画像を返す関数から保存する

#include "app/ProjectSaver.h"
#include "core/Channel.h"
#include "core/Document.h"
#include "io/ProjectWriter.h"
#include "render/PaintTextures.h"
#include "rhi/Types.h"

#include <gtest/gtest.h>

#include <zip/zip.h>

#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QObject>
#include <QString>
#include <QTemporaryDir>
#include <QTimer>

#include <cstddef>
#include <cstdint>
#include <new>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace {

using ppa3d::app::LayerImageRef;
using ppa3d::app::LayerReader;
using ppa3d::app::ProjectSaver;
using ppa3d::core::Channel;
using ppa3d::core::LayerId;
using ppa3d::render::LayerRead;
using ppa3d::rhi::ReadbackStatus;

constexpr int kTimeoutMs = 10000;

/// 画素の値（中身は確かめない）
constexpr std::uint8_t kPixelValue = 9;

LayerRead readyImage(Channel channel)
{
    LayerRead read{.status = ReadbackStatus::Ready, .image = {}};
    read.image.format = ppa3d::core::channelFormat(channel);
    read.image.width = 1;
    read.image.height = 1;
    read.image.pixels.assign(ppa3d::core::bytesPerTexel(read.image.format), kPixelValue);
    return read;
}

/// いつもすぐに読める GPU の代わり。cancel を呼んだら released を true にする
LayerReader readyReader(bool* released = nullptr)
{
    return LayerReader{.poll = [](LayerId, Channel channel) { return readyImage(channel); },
                       .cancel =
                           [released] {
                               if (released != nullptr) {
                                   *released = true;
                               }
                           }};
}

/// 終わるまでイベントを回す。終わらなければ空
std::optional<ProjectSaver::Outcome> runToEnd(ProjectSaver& saver)
{
    std::optional<ProjectSaver::Outcome> result;
    QEventLoop loop;
    QObject::connect(&saver, &ProjectSaver::finished, &loop, [&](ProjectSaver::Outcome outcome) {
        result = outcome;
        loop.quit();
    });
    QTimer::singleShot(kTimeoutMs, &loop, &QEventLoop::quit);
    saver.start();
    loop.exec();
    return result;
}

/// zip のエントリーの名前（読めなければ空）
std::set<std::string> entryNames(const QString& path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return {};
    }
    const QByteArray bytes = file.readAll();
    zip_t* zip = zip_stream_open(bytes.constData(), static_cast<std::size_t>(bytes.size()), 0, 'r');
    if (zip == nullptr) {
        return {};
    }
    std::set<std::string> names;
    const auto total = zip_entries_total(zip);
    for (decltype(zip_entries_total(zip)) i = 0; i < total; ++i) {
        if (zip_entry_openbyindex(zip, static_cast<std::size_t>(i)) == 0) {
            names.insert(zip_entry_name(zip));
            zip_entry_close(zip);
        }
    }
    zip_stream_close(zip);
    return names;
}

QByteArray readAll(const QString& path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray{};
}

/// フォルダの中のファイルの数
qsizetype fileCount(const QTemporaryDir& folder)
{
    return QDir(folder.path()).entryList(QDir::Files).size();
}

/// 保存する 3 枚（レイヤー 2 つ。2 つ目はチャンネル 2 つ）
std::vector<LayerImageRef> threeImages()
{
    return {{.layer = LayerId{1}, .channel = Channel::BaseColor},
            {.layer = LayerId{4}, .channel = Channel::BaseColor},
            {.layer = LayerId{4}, .channel = Channel::Roughness}};
}

/// path に画像の無いプロジェクトを保存しておく
void saveFirstVersion(const QString& path)
{
    ProjectSaver first(readyReader(), path, "first", {});
    ASSERT_EQ(runToEnd(first), ProjectSaver::Outcome::Saved);
}

} // namespace

TEST(ProjectSaverTest, WaitsForTheGpuAndReportsProgress)
{
    const QTemporaryDir folder;
    std::vector<std::pair<LayerId, Channel>> polled;
    ProjectSaver saver(LayerReader{.poll =
                                       [&](LayerId layer, Channel channel) {
                                           polled.emplace_back(layer, channel);
                                           // 1 回目はまだ終わっていない
                                           return polled.size() % 2 == 1 ? LayerRead{}
                                                                         : readyImage(channel);
                                       },
                                   .cancel = [] {}},
                       folder.filePath("robot.3dppa"),
                       "{}",
                       threeImages());
    std::vector<std::size_t> progress;
    QObject::connect(&saver, &ProjectSaver::progressed, &saver, [&](std::size_t saved) {
        progress.push_back(saved);
    });
    EXPECT_EQ(runToEnd(saver), ProjectSaver::Outcome::Saved);
    EXPECT_EQ(polled.size(), 6U);
    EXPECT_EQ(progress, (std::vector<std::size_t>{1, 2, 3}));
    EXPECT_EQ(saver.savedImages(), 3U);
}

TEST(ProjectSaverTest, SavesTheJsonAndEveryLayerImage)
{
    const QTemporaryDir folder;
    const QString path = folder.filePath(QString::fromUtf8("ロボット.3dppa"));
    ProjectSaver saver(readyReader(), path, "{\"format\":\"3dppa-project\"}\n", threeImages());
    EXPECT_EQ(runToEnd(saver), ProjectSaver::Outcome::Saved);
    EXPECT_EQ(entryNames(path),
              (std::set<std::string>{"project.json",
                                     "layers/1/baseColor.png",
                                     "layers/4/baseColor.png",
                                     "layers/4/roughness.png"}));
    EXPECT_EQ(fileCount(folder), 1); // 一時ファイルを残さない
}

TEST(ProjectSaverTest, KeepsTheExistingFileWhenReadingFails)
{
    const QTemporaryDir folder;
    const QString path = folder.filePath("robot.3dppa");
    saveFirstVersion(path);
    const QByteArray before = readAll(path);
    ProjectSaver failed(LayerReader{.poll =
                                        [](LayerId, Channel) {
                                            return LayerRead{.status = ReadbackStatus::Failed,
                                                             .image = {}};
                                        },
                                    .cancel = [] {}},
                        path,
                        "second",
                        threeImages());
    EXPECT_EQ(runToEnd(failed), ProjectSaver::Outcome::ReadFailed);
    EXPECT_EQ(readAll(path), before);
    EXPECT_EQ(fileCount(folder), 1);
}

TEST(ProjectSaverTest, DoesNotLetExceptionsOut)
{
    // 大きな画像のメモリを確保できないときも、例外を外に出さない
    const QTemporaryDir folder;
    const QString path = folder.filePath("robot.3dppa");
    saveFirstVersion(path);
    const QByteArray before = readAll(path);
    bool released = false;
    ProjectSaver throwing(LayerReader{.poll = [](LayerId, Channel) -> LayerRead {
                                          throw std::bad_alloc();
                                      },
                                      .cancel = [&released] { released = true; }},
                          path,
                          "third",
                          threeImages());
    EXPECT_EQ(runToEnd(throwing), ProjectSaver::Outcome::ReadFailed);
    EXPECT_TRUE(released);
    EXPECT_EQ(readAll(path), before);
    EXPECT_EQ(fileCount(folder), 1);
}

TEST(ProjectSaverTest, ReportsWhyItCannotWrite)
{
    const QTemporaryDir folder;
    ProjectSaver unwritable(readyReader(),
                            folder.filePath("missing/robot.3dppa"),
                            "{}",
                            threeImages());
    EXPECT_EQ(runToEnd(unwritable), ProjectSaver::Outcome::WriteFailed);
    EXPECT_EQ(unwritable.writeError().code, ppa3d::io::ProjectErrorCode::CreateFailed);

    EXPECT_EQ(fileCount(folder), 0);
}

TEST(ProjectSaverTest, SavesTheSixteenBitHeight)
{
    // 16bit の高さ（RG16）も保存できる（#112、ADR-069）
    const QTemporaryDir folder;
    const QString path = folder.filePath("robot.3dppa");
    ProjectSaver height(readyReader(),
                        path,
                        "{}",
                        {{.layer = LayerId{1}, .channel = Channel::Height}});
    EXPECT_EQ(runToEnd(height), ProjectSaver::Outcome::Saved);
    EXPECT_EQ(fileCount(folder), 1);
}

TEST(ProjectSaverTest, CancelLeavesNoFile)
{
    // 1 枚書いたところでやめる。途中のファイルは残さない
    const QTemporaryDir folder;
    bool released = false;
    ProjectSaver cancelled(readyReader(&released),
                           folder.filePath("robot.3dppa"),
                           "{}",
                           threeImages());
    QObject::connect(&cancelled, &ProjectSaver::progressed, &cancelled, &ProjectSaver::cancel);
    EXPECT_EQ(runToEnd(cancelled), ProjectSaver::Outcome::Cancelled);
    EXPECT_TRUE(released); // GPU の読み戻しを残さない
    EXPECT_EQ(cancelled.savedImages(), 1U);
    EXPECT_EQ(fileCount(folder), 0);
}

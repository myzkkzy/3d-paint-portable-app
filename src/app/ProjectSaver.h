#pragma once

// プロジェクトの保存の進行（#96、ADR-057）
//   別のスレッドで zip を開いて project.json を書き、レイヤーの画像を 1 枚ずつ
//   「GPU から読む（待たずに調べる）→ 別のスレッドで PNG にして zip に足す」を繰り返し、最後に置き換える。
//   一度に持つ画像は 1 枚だけ。UI のスレッドは止めない。テクスチャの書き出し（TextureExporter）と同じ作り

#include "core/Channel.h"
#include "core/Document.h"
#include "io/ProjectWriter.h"
#include "render/PaintTextures.h"

#include <QElapsedTimer>
#include <QObject>
#include <QString>
#include <QTimer>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <future>
#include <memory>
#include <string>
#include <vector>

namespace ppa3d::app {

/// レイヤーのテクスチャを GPU から読む窓口（main.cpp が render::PaintTextures につなぐ）
struct LayerReader
{
    /// layer の channel のテクスチャを読む。Ready か Failed になるまで繰り返し呼ぶ
    std::function<render::LayerRead(core::LayerId layer, core::Channel channel)> poll;
    /// 途中の読み戻しをやめる
    std::function<void()> cancel;
};

/// 保存するレイヤーの画像 1 枚
struct LayerImageRef
{
    core::LayerId layer{};
    core::Channel channel = core::Channel::BaseColor;
};

class ProjectSaver : public QObject
{
    Q_OBJECT

public:
    enum class Outcome : std::uint8_t {
        Saved,      ///< 書き終えて置き換えた
        Cancelled,  ///< 途中でやめた（元のファイルは残る）
        ReadFailed, ///< GPU から読めなかった（元のファイルは残る）
        WriteFailed ///< ファイルに書けなかった（writeError。元のファイルは残る）
    };

    /// path に、project_json と images の画像を書く。start を呼ぶまで始めない
    ProjectSaver(LayerReader reader,
                 const QString& path,
                 std::string project_json,
                 std::vector<LayerImageRef> images,
                 QObject* parent = nullptr);
    /// 書いている途中なら、書き終わるのを待ってから一時ファイルを消す
    ~ProjectSaver() override;

    ProjectSaver(const ProjectSaver&) = delete;
    ProjectSaver& operator=(const ProjectSaver&) = delete;
    ProjectSaver(ProjectSaver&&) = delete;
    ProjectSaver& operator=(ProjectSaver&&) = delete;

    void start();
    /// やめる。書いている途中の画像は最後まで書き、その後に finished を出す
    void cancel();

    /// 保存先
    [[nodiscard]] const QString& path() const noexcept { return m_path; }
    /// 保存する画像の数
    [[nodiscard]] std::size_t imageCount() const noexcept { return m_images.size(); }
    /// 書き終えた画像の数
    [[nodiscard]] std::size_t savedImages() const noexcept { return m_current; }
    [[nodiscard]] const io::ProjectError& writeError() const noexcept { return m_writeError; }

signals:
    /// 画像を 1 枚書き終えた
    void progressed(std::size_t saved_images);
    /// 終わった（この後は何もしない）
    void finished(ppa3d::app::ProjectSaver::Outcome outcome);

private:
    /// 今の段階
    enum class Stage : std::uint8_t {
        Open,   ///< zip を開き、project.json を書く
        Images, ///< レイヤーの画像を 1 枚ずつ書く
        Commit, ///< zip を閉じて置き換える
        Done,
    };

    void step();
    void readImage();
    void finishWriting();
    /// task を別のスレッドで始める
    void launch(std::function<io::ProjectError()> task);
    void finish(Outcome outcome);

    LayerReader m_reader;
    QString m_path;
    std::string m_projectJson;
    std::vector<LayerImageRef> m_images;
    QTimer m_timer;
    QElapsedTimer m_elapsed;
    Stage m_stage = Stage::Open;
    std::size_t m_current = 0;
    bool m_cancelled = false;
    io::ProjectError m_writeError;
    /// m_writing より先に宣言する（後に壊すので、書いている途中に壊さない）
    std::unique_ptr<io::ProjectWriter> m_writer;
    /// 書いている途中の処理（std::async なので、破棄すると終わるまで待つ）
    std::future<io::ProjectError> m_writing;
};

} // namespace ppa3d::app

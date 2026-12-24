#pragma once

// プロジェクトを開くときの、レイヤーの画像の読み込みの進行（#97、ADR-058）
//   レイヤーの画像を 1 枚ずつ「別のスレッドで zip から取り出して画素に戻す → UI のスレッドで GPU に送る」を繰り返す。
//   モデルに付いているテクスチャをレイヤーに読み込むときも、画素に戻す関数を替えて使う（#110、ADR-076）。
//   一度に持つ画像は 1 枚だけ。UI のスレッドは、GPU に送る間（完了を待つ）のほかは止めない。
//   保存（ProjectSaver）と同じ作り

#include "app/ProjectSaver.h"
#include "core/Channel.h"
#include "core/Document.h"
#include "core/Image.h"
#include "io/ProjectJson.h"
#include "io/ProjectReader.h"

#include <QElapsedTimer>
#include <QObject>
#include <QString>
#include <QTimer>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <future>
#include <memory>
#include <vector>

namespace ppa3d::app {

/// レイヤーのテクスチャを作って画素を送る窓口（main.cpp が render::PaintTextures::uploadLayer につなぐ）。
/// 送れなければ false
using LayerUploader = std::function<
    bool(core::LayerId layer, core::Channel channel, const core::TextureImage& image)>;

/// レイヤーの画像を画素に戻す関数。別のスレッドから 1 つずつ呼ぶ
using LayerImageReader = std::function<
    io::ProjectReadError(core::LayerId layer, core::Channel channel, core::TextureImage& image)>;

class ProjectLoader : public QObject
{
    Q_OBJECT

public:
    enum class Outcome : std::uint8_t {
        Loaded,      ///< すべての画像を送った
        Cancelled,   ///< 途中でやめた
        ReadFailed,  ///< 画像を読めなかった（readError）
        UploadFailed ///< GPU に送れなかった（メモリ不足など）
    };

    /// 画像を読めなかったときにどうするか
    enum class OnReadError : std::uint8_t {
        Stop, ///< ReadFailed で終わる（プロジェクト）
        Skip, ///< その画像を送らずに続ける（モデルのテクスチャ。skippedImages で分かる）
    };

    /// reader で images の画像を読み、uploader で GPU に送る。start を呼ぶまで始めない
    ProjectLoader(LayerImageReader reader,
                  LayerUploader uploader,
                  std::vector<LayerImageRef> images,
                  OnReadError on_read_error,
                  QObject* parent = nullptr);
    /// reader（open 済み）から images の画像を読み、uploader で GPU に送る。start を呼ぶまで始めない
    ProjectLoader(std::unique_ptr<io::ProjectReader> reader,
                  LayerUploader uploader,
                  std::vector<LayerImageRef> images,
                  QObject* parent = nullptr);
    /// 読んでいる途中なら、読み終わるのを待ってから壊す
    ~ProjectLoader() override;

    ProjectLoader(const ProjectLoader&) = delete;
    ProjectLoader& operator=(const ProjectLoader&) = delete;
    ProjectLoader(ProjectLoader&&) = delete;
    ProjectLoader& operator=(ProjectLoader&&) = delete;

    void start();
    /// やめる。読んでいる途中の画像は最後まで読み、その後に finished を出す
    void cancel();

    /// 読む画像の数
    [[nodiscard]] std::size_t imageCount() const noexcept { return m_images.size(); }
    /// GPU に送り終えた（読めずに飛ばしたものを含む）画像の数
    [[nodiscard]] std::size_t loadedImages() const noexcept { return m_current; }
    [[nodiscard]] const io::ProjectReadError& readError() const noexcept { return m_readError; }
    /// 読めなかったので送らなかった画像（OnReadError::Skip のとき）
    [[nodiscard]] const std::vector<LayerImageRef>& skippedImages() const noexcept
    {
        return m_skipped;
    }

signals:
    /// 画像を 1 枚送り終えた
    void progressed(std::size_t loaded_images);
    /// 終わった（この後は何もしない）
    void finished(ppa3d::app::ProjectLoader::Outcome outcome);

private:
    /// 画像を読んだ結果（別のスレッドから返す）
    struct Decoded
    {
        io::ProjectReadError error;
        core::TextureImage image;
    };

    void step();
    /// 読み終わった画像を GPU に送る
    void upload();
    void finish(Outcome outcome);

    /// m_decoding より先に宣言する（後に壊すので、読んでいる途中に壊さない）
    LayerImageReader m_reader;
    LayerUploader m_uploader;
    std::vector<LayerImageRef> m_images;
    std::vector<LayerImageRef> m_skipped;
    OnReadError m_onReadError;
    QTimer m_timer;
    QElapsedTimer m_elapsed;
    std::size_t m_current = 0;
    bool m_cancelled = false;
    bool m_done = false;
    io::ProjectReadError m_readError;
    /// 読んでいる途中の処理（std::async なので、破棄すると終わるまで待つ）
    std::future<Decoded> m_decoding;
};

} // namespace ppa3d::app

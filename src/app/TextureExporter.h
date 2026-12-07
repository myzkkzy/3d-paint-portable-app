#pragma once

// テクスチャの書き出しの進行（#86、ADR-048）
//   1 枚ずつ「GPU から読む（待たずに調べる）→ 別のスレッドで PNG にして書く」を繰り返す。
//   一度に持つ画像は 1 枚だけ。UI のスレッドは止めない。

#include "core/Image.h"
#include "io/PngWriter.h"
#include "render/PaintTextures.h"

#include <QObject>
#include <QString>
#include <QStringList>
#include <QTimer>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <future>

namespace ppa3d::app {

/// 合成した後のテクスチャを GPU から読む窓口（main.cpp が render::PaintTextures につなぐ）
struct TextureReader
{
    /// texture_set 番目のテクスチャセットを読む。Ready か Failed になるまで繰り返し呼ぶ
    std::function<render::CompositeRead(std::size_t texture_set)> poll;
    /// 途中の読み戻しをやめる
    std::function<void()> cancel;
};

class TextureExporter : public QObject
{
    Q_OBJECT

public:
    enum class Outcome : std::uint8_t {
        Saved,      ///< すべて書いた
        Cancelled,  ///< 途中でやめた
        ReadFailed, ///< GPU から読めなかった
        WriteFailed ///< ファイルに書けなかった（writeError）
    };

    /// paths[i] に i 番目のテクスチャセットを書く。start を呼ぶまで始めない
    TextureExporter(TextureReader reader, QStringList paths, QObject* parent = nullptr);
    /// 書いている途中のファイルがあれば、書き終わるのを待つ
    ~TextureExporter() override;

    TextureExporter(const TextureExporter&) = delete;
    TextureExporter& operator=(const TextureExporter&) = delete;
    TextureExporter(TextureExporter&&) = delete;
    TextureExporter& operator=(TextureExporter&&) = delete;

    void start();
    /// やめる。書いている途中のファイルは最後まで書き、その後に finished を出す
    void cancel();

    /// 書き終えたファイルの数
    [[nodiscard]] qsizetype savedCount() const noexcept { return m_current; }
    /// 今のファイル（失敗したときは、失敗したファイル）
    [[nodiscard]] QString currentPath() const { return m_paths.value(m_current); }
    [[nodiscard]] const io::ExportError& writeError() const noexcept { return m_writeError; }

signals:
    /// 1 枚書き終えた
    void progressed(qsizetype saved);
    /// 終わった（この後は何もしない）
    void finished(ppa3d::app::TextureExporter::Outcome outcome);

private:
    void step();
    void readTexture();
    void finishWriting();
    void finish(Outcome outcome);

    TextureReader m_reader;
    QStringList m_paths;
    QTimer m_timer;
    qsizetype m_current = 0;
    bool m_cancelled = false;
    io::ExportError m_writeError;
    /// 書いている途中のファイル（std::async なので、破棄すると終わるまで待つ）
    std::future<io::ExportError> m_writing;
};

} // namespace ppa3d::app

#pragma once

// プロジェクトファイル（zip）の書き込み（#96、ADR-014、ADR-057）。kubazip は ProjectWriter.cpp の中だけで使う
//   保存先の隣の一時ファイル（<名前>.3dppa.tmp）に書き、commit で閉じてから置き換える。
//   commit しないまま破棄すると一時ファイルを消すので、途中で失敗しても今あるファイルは残る。
//   GPU も Qt も使わないので、別のスレッドから呼べる（同時に呼ばないこと）。例外は投げない

#include "core/Image.h"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>

namespace ppa3d::io {

/// 保存に失敗した理由（利用者向けの文言は app で作る。ADR-011）
enum class ProjectErrorCode : std::uint8_t {
    None,
    /// 一時ファイルを作れない（フォルダが無い・書き込みを許されていないなど）
    CreateFailed,
    /// 書いている途中で失敗した（ディスクの空きが無いなど）
    WriteFailed,
    /// 今あるファイルを置き換えられない（読み取り専用・ほかのアプリが使っているなど）
    ReplaceFailed,
    /// 画像の大きさと中身が合わない・空
    InvalidImage,
    /// PNG に圧縮できない（メモリ不足など）
    EncodeFailed,
    /// 開いていない・commit の後に書こうとした
    NotOpen,
};

struct ProjectError
{
    ProjectErrorCode code = ProjectErrorCode::None;
    /// ログ用の説明（英語）
    std::string detail;

    [[nodiscard]] bool ok() const noexcept { return code == ProjectErrorCode::None; }
};

class ProjectWriter
{
public:
    /// path に書く準備をする（ファイルはまだ作らない）
    explicit ProjectWriter(std::filesystem::path path);
    /// commit していなければ、書きかけの一時ファイルを消す
    ~ProjectWriter();

    ProjectWriter(const ProjectWriter&) = delete;
    ProjectWriter& operator=(const ProjectWriter&) = delete;
    ProjectWriter(ProjectWriter&&) = delete;
    ProjectWriter& operator=(ProjectWriter&&) = delete;

    /// 一時ファイルを作り、zip を書き始める
    [[nodiscard]] ProjectError open() noexcept;
    /// name のエントリーに bytes を書く（圧縮しない。ADR-057）
    [[nodiscard]] ProjectError addEntry(std::string_view name, std::string_view bytes) noexcept;
    /// image を PNG にして name のエントリーに書く（値はテクスチャの形式のまま。ADR-057）。
    /// RG の形式（ラフネス・メタリック・高さ）は、値と不透明度をグレーとアルファで入れる（ADR-069）
    [[nodiscard]] ProjectError addImage(std::string_view name,
                                        const core::TextureImage& image) noexcept;
    /// zip を閉じ、一時ファイルで path を置き換える。失敗したら一時ファイルを消す
    [[nodiscard]] ProjectError commit() noexcept;

    /// 書いているファイルのパス
    [[nodiscard]] const std::filesystem::path& path() const noexcept { return m_path; }
    /// 一時ファイルのパス（path に .tmp を付けたもの）
    [[nodiscard]] const std::filesystem::path& temporaryPath() const noexcept
    {
        return m_temporary;
    }

private:
    /// 16bit の画像（RG16）を書く（#112 の libpng）
    [[nodiscard]] ProjectError addImage16(std::string_view name, const core::TextureImage& image);

    struct Archive;

    /// zip とファイルを閉じる。閉じるときに書けなければ false
    [[nodiscard]] bool closeArchive() noexcept;
    void discard() noexcept;

    std::filesystem::path m_path;
    std::filesystem::path m_temporary;
    std::unique_ptr<Archive> m_archive;
};

} // namespace ppa3d::io

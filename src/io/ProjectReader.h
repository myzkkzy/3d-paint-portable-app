#pragma once

// プロジェクトファイル（zip）の読み込み（#97、ADR-014、ADR-057、ADR-058）。kubazip と stb_image は
// ProjectReader.cpp の中だけで使う
//   open で project.json を読み、確保済みのチャンネルの画像がすべてあり、大きさが合うかまで確かめる
//   （画素に戻すのは readImage。一度に持つ画像を 1 枚にするため）。
//   GPU も Qt も使わないので、別のスレッドから呼べる（同時に呼ばないこと）。例外は投げない

#include "core/Channel.h"
#include "core/Document.h"
#include "core/Image.h"
#include "io/ProjectJson.h"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>

namespace ppa3d::io {

class ProjectReader
{
public:
    ProjectReader();
    ~ProjectReader();

    ProjectReader(const ProjectReader&) = delete;
    ProjectReader& operator=(const ProjectReader&) = delete;
    ProjectReader(ProjectReader&&) = delete;
    ProjectReader& operator=(ProjectReader&&) = delete;

    /// path の zip を開いて project.json を読む。確保済みのチャンネルの画像がすべてあり、
    /// PNG の大きさがドキュメントの解像度と同じかも確かめる（画素には戻さない）
    [[nodiscard]] ProjectReadError open(const std::filesystem::path& path) noexcept;
    /// open で読んだ中身を取り出す（一度だけ。開いていなければ空）
    [[nodiscard]] std::optional<ProjectContents> takeContents() noexcept;
    /// layer_id のレイヤーの channel の画像を画素に戻す（形式はテクスチャと同じ。core::channelFormat）
    [[nodiscard]] ProjectReadError readImage(core::LayerId layer_id,
                                             core::Channel channel,
                                             core::TextureImage& image) noexcept;
    /// zip とファイルを閉じる（デストラクタでも閉じる）
    void close() noexcept;

private:
    struct Archive;

    std::unique_ptr<Archive> m_archive;
    std::optional<ProjectContents> m_contents;
    /// ドキュメントのテクスチャの 1 辺
    std::uint32_t m_size = 0;
};

} // namespace ppa3d::io

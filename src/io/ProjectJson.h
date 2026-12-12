#pragma once

// プロジェクトファイルの project.json（#96、ADR-057）。nlohmann-json は ProjectJson.cpp の中だけで使う

#include "core/Channel.h"
#include "core/Document.h"
#include "core/Mesh.h"

#include <cstddef>
#include <filesystem>
#include <string>
#include <string_view>

namespace ppa3d::io {

/// プロジェクトファイルの拡張子（ADR-057）
inline constexpr std::string_view kProjectExtension = ".3dppa";
/// project.json の形式バージョン（形を変えたら上げる。ADR-057）
inline constexpr int kProjectFormatVersion = 1;
/// zip の中の project.json の名前
inline constexpr std::string_view kProjectJsonEntry = "project.json";

/// プロジェクトが参照するモデル（ADR-014）
struct ModelReference
{
    /// モデルのファイルの絶対パス
    std::filesystem::path path;
    /// 保存したときの頂点数と UV の範囲（開いたモデルと違えば警告する。F-22）
    std::size_t vertexCount = 0;
    core::UvBounds uvBounds;
};

/// project.json の中身
struct ProjectDescription
{
    /// 保存するドキュメント（nullptr にしない）
    const core::Document* document = nullptr;
    ModelReference model;
    /// 保存するプロジェクトファイルのパス（モデルの相対パスを求めるのに使う）
    std::filesystem::path projectPath;
    /// 保存したアプリの版
    std::string_view appVersion;
};

/// project.json の文字列（UTF-8、字下げ 2 文字）を作る。
/// モデルの相対パスは projectPath のフォルダから求め、求められなければ（ドライブが違うなど）書かない。
/// 名前の中の UTF-8 として正しくないバイトは置き換える。メモリ不足では例外を投げる
[[nodiscard]] std::string makeProjectJson(const ProjectDescription& description);

/// zip の中のレイヤーの画像の名前（layers/<ID>/<チャンネル>.png）
[[nodiscard]] std::string layerImageEntry(core::LayerId layer_id, core::Channel channel);

/// ブレンドモードの、project.json の中の名前（"normal" など。翻訳しない）
[[nodiscard]] std::string_view blendModeName(core::BlendMode mode) noexcept;

} // namespace ppa3d::io

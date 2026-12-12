#pragma once

// プロジェクトファイルの project.json（#96、#97、ADR-057）。nlohmann-json は ProjectJson.cpp の中だけで使う

#include "core/Channel.h"
#include "core/Document.h"
#include "core/Mesh.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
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
/// blendModeName の名前をブレンドモードにする。知らない名前なら nullopt
[[nodiscard]] std::optional<core::BlendMode> parseBlendMode(std::string_view name) noexcept;

// 読み込み（#97）

/// プロジェクトファイルを開けなかった理由（利用者向けの文言は app で作る。ADR-011）
enum class ProjectReadErrorCode : std::uint8_t {
    None,
    /// ファイルを開けない・読めない（無い・ほかのアプリが使っているなど）
    OpenFailed,
    /// プロジェクトファイルではない（zip でない・project.json が無い・format が違う）
    NotAProject,
    /// project.json が JSON として読めない
    BrokenJson,
    /// このアプリより新しい形式バージョンで保存された
    TooNew,
    /// 必須のキーが無い・型が違う・構造が正しくない（ID が重なっているなど）
    InvalidContent,
    /// project.json にあるレイヤーの画像が無い
    MissingImage,
    /// レイヤーの画像が PNG として読めない・大きさが違う
    InvalidImage,
};

struct ProjectReadError
{
    ProjectReadErrorCode code = ProjectReadErrorCode::None;
    /// ログ用の説明（英語）
    std::string detail;

    [[nodiscard]] bool ok() const noexcept { return code == ProjectReadErrorCode::None; }
};

/// project.json に保存されていたモデルの参照
struct SavedModelReference
{
    /// プロジェクトファイルのフォルダからの相対パス（無ければ空）
    std::filesystem::path relativePath;
    /// 保存したときの絶対パス（無ければ空）
    std::filesystem::path absolutePath;
    /// 保存したときの頂点数（無ければ 0）
    std::size_t vertexCount = 0;
    /// 保存したときの UV の範囲（無ければ空）
    std::optional<core::UvBounds> uvBounds;
};

/// project.json の中身
struct ProjectContents
{
    int formatVersion = kProjectFormatVersion;
    SavedModelReference model;
    /// どのチャンネルも、画素はまだ無い（レイヤーの画像を GPU に送ってから使う）
    core::Document document;
};

struct ProjectParseResult
{
    ProjectReadError error;
    /// error が無いときだけ入る
    std::optional<ProjectContents> contents;
};

/// project.json を読む（ADR-057 の「読み込みの決まり」）。
/// 知らないキーは無視し、知らないブレンドモードは通常に、知らないチャンネルは読み飛ばす（警告のログを出す）。
/// 古い形式バージョンは今の形に直して読む。例外は投げない
[[nodiscard]] ProjectParseResult parseProjectJson(std::string_view text) noexcept;

/// 保存されていたモデルを探す。プロジェクトファイルのフォルダからの相対パス、保存したときの絶対パスの順に、
/// ファイルがあるものを返す。どちらにも無ければ nullopt
[[nodiscard]] std::optional<std::filesystem::path> locateModel(
    const std::filesystem::path& project_path, const SavedModelReference& model);

} // namespace ppa3d::io

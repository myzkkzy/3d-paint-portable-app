#pragma once

// モデルの読み込みの窓口（ADR-006、ADR-026）。Qt・Vulkan に依存しない
//   失敗は例外ではなく ImportResult のエラーコードで返す。利用者向けの文言は app で作る（ADR-011）。

#include "core/Mesh.h"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <utility>

namespace ppa3d::io {

enum class ImportErrorCode : std::uint8_t {
    None,              ///< 失敗していない
    FileNotFound,      ///< ファイルが無い・開けない
    UnsupportedFormat, ///< 拡張子が対応していない形式
    ParseFailed,       ///< ファイルが壊れている・読めない
    NoTriangles,       ///< 三角形が 1 つも無い（点や線だけ、空のシーン）
    TooLarge,          ///< 頂点が多すぎる（インデックスが 32bit に収まらない）
};

struct ImportError
{
    ImportErrorCode code = ImportErrorCode::None;
    /// ログ用の英語の詳細（ライブラリのメッセージなど）。画面には出さない
    std::string detail;
};

/// 読み込みの結果。model か error のどちらかを持つ
struct ImportResult
{
    std::optional<core::Model> model;
    ImportError error;

    [[nodiscard]] static ImportResult success(core::Model value)
    {
        return ImportResult{.model = std::move(value), .error = {}};
    }
    [[nodiscard]] static ImportResult failure(ImportErrorCode code, std::string detail)
    {
        return ImportResult{.model = std::nullopt,
                            .error = {.code = code, .detail = std::move(detail)}};
    }
};

class IImporter
{
public:
    IImporter() = default;
    virtual ~IImporter() = default;

    IImporter(const IImporter&) = delete;
    IImporter& operator=(const IImporter&) = delete;
    IImporter(IImporter&&) = delete;
    IImporter& operator=(IImporter&&) = delete;

    /// 拡張子から、読める形式か（ファイルの中身は見ない）
    [[nodiscard]] virtual bool canImport(const std::filesystem::path& path) const = 0;

    /// path のモデルを読み込む。座標系・面の向き・UV の向きはそろえて返す（core/Mesh.h）
    [[nodiscard]] virtual ImportResult importModel(const std::filesystem::path& path) = 0;
};

} // namespace ppa3d::io

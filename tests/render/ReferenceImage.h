#pragma once

// 基準画像との比較（#28 で OffscreenTriangleTest に書いたものを、#31 で共通にした。ADR-021）
//
// 基準画像の作り直し：描画を意図して変えたときは、環境変数 PPA3D_UPDATE_REFERENCE_IMAGES=1 を付けて
// 実行すると、比べずに基準画像（assets/test/render/）を書き出す。書き出した画像は目で確かめてからコミットする。

#include "render/Image.h"
#include "rhi/Surface.h"

#include <gtest/gtest.h>

#include <filesystem>
#include <string_view>

namespace ppa3d::test {

/// 背景の色（リニア）。アプリのビューポートと同じ暗い灰色（sRGB で 43 前後）
inline constexpr rhi::Color kReferenceClearColor{.r = 0.0242F, .g = 0.0242F, .b = 0.0242F};

/// 許容誤差（ADR-021）。GPU によって色の補間の丸めや縁のラスタライズがわずかに違う。
/// Intel UHD Graphics 730 で作った基準画像と RTX 3060 の差は、1 チャンネル最大 1・違う画素 0 だった。
/// 色は 2 まで同じとみなし、縁の違いに備えて違う画素は 0.1%（256×256 で 65 画素）まで許す
inline constexpr ImageTolerance kReferenceTolerance{.channel = 2, .mismatchRatio = 0.001};

/// 環境変数 PPA3D_UPDATE_REFERENCE_IMAGES が "1" か（基準画像を書き出すか）
[[nodiscard]] bool updateReferenceImagesRequested();

/// 基準画像 name（拡張子なし）の場所
[[nodiscard]] std::filesystem::path referenceImagePath(std::string_view name);

/// actual を基準画像 name と比べる。一致しなければ実際の画像と差分画像をビルドフォルダに書き出す
[[nodiscard]] testing::AssertionResult matchesReference(std::string_view name,
                                                        const Image& actual,
                                                        std::string_view gpu_name);

} // namespace ppa3d::test

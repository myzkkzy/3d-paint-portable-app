#pragma once

// モデルに付いているテクスチャを、レイヤーのチャンネルの画素に直す（#110、F-19、ADR-076）
//   画像（PNG・JPEG）はモデルの読み込み（AssimpImporter）がファイルの中身のまま core::Model に入れている。
//   画素に戻すのは時間がかかるので、app が別のスレッドで 1 枚ずつ呼ぶ

#include "core/Channel.h"
#include "core/Image.h"
#include "core/Mesh.h"

#include <cstdint>
#include <span>
#include <string>

namespace ppa3d::io {

/// bytes（画像のファイルの中身）が、読める形式（PNG・JPEG、8K まで）か。見出しだけを調べる
[[nodiscard]] bool canReadModelImage(std::span<const std::uint8_t> bytes) noexcept;

/// source を画素に戻し、channel のレイヤーの画像（1 辺 size、塗ってある所は不透明）にして image に入れる。
///   - ベースカラー：RGB に factor の xyz を掛ける（リニアで計算し、sRGB で入れる）。画像の A は使わない
///   - ラフネス・メタリック：glTF の決まりで G・B の値を使い、factor の x を掛ける
///   - 法線：factor の x（glTF の scale）を XY に掛け、長さを 1 に直す
///   大きさが違えばリサンプルする（core/ImageResample.h）。
/// 読めなければ false にして、detail にログ用の英語の理由を入れる
[[nodiscard]] bool readModelTexture(const core::ModelImage& source,
                                    core::Channel channel,
                                    const glm::vec4& factor,
                                    std::uint32_t size,
                                    core::TextureImage& image,
                                    std::string& detail) noexcept;

} // namespace ppa3d::io

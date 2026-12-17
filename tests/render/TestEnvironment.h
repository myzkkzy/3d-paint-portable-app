#pragma once

// 描画テストで使う環境光（#107、ADR-073）
//   基準画像は、アプリと同じ同梱の HDRI（assets/environments/。LFS）で照らして描く

#include "core/Lighting.h"

namespace ppa3d::test {

/// 同梱の HDRI（studio_small_09_1k.hdr）。最初に呼んだときに読む。読めなければ std::runtime_error を投げる
[[nodiscard]] const core::EnvironmentImage& studioEnvironment();

} // namespace ppa3d::test

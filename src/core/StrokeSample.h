#pragma once

#include <glm/vec2.hpp>

namespace ppa3d::core {

/// ブラシ入力の1サンプル。
/// マウス入力では pressure = 1.0 固定。筆圧対応（M6）で QTabletEvent から設定する。
struct StrokeSample
{
    glm::vec2 pos{0.0f};    ///< ビューポート座標（ピクセル）
    float pressure = 1.0f;  ///< 筆圧 0.0〜1.0
    glm::vec2 tilt{0.0f};   ///< 傾き（度）
    double timestamp = 0.0; ///< 秒
};

} // namespace ppa3d::core

#pragma once

// 初期化の失敗（回復不能なので例外で返す）。#36 で rhi/vulkan から rhi に移した（render も使う。ADR-030）

#include <cstdint>
#include <stdexcept>
#include <string>

namespace ppa3d::rhi {

/// 初期化の失敗の種類。app はこれを見て利用者向けの文言を選ぶ
enum class InitErrorCode : std::uint8_t {
    LoaderNotFound,       ///< Vulkan のローダー（vulkan-1.dll）が無い
    ApiVersionTooOld,     ///< ローダーが Vulkan 1.3 に対応していない
    CreateFailed,         ///< vkCreateInstance が失敗した
    NoSuitableGpu,        ///< 必須の機能に対応した GPU が無い
    DeviceCreateFailed,   ///< vkCreateDevice が失敗した
    SurfaceCreateFailed,  ///< ウィンドウの surface を作れない・表示に使えない
    ShaderLoadFailed,     ///< シェーダー（shaders/*.spv）が無い・壊れている・作れない
    ResourceCreateFailed, ///< 描画に使うバッファ・descriptor などを作れない（GPU のメモリ不足など）
};

/// 描画の初期化の失敗（回復不能なので例外で返す）。what() はログ用の英語
class InitError : public std::runtime_error
{
public:
    InitError(InitErrorCode code, const std::string& message)
        : std::runtime_error(message)
        , m_code(code)
    {}

    [[nodiscard]] InitErrorCode code() const noexcept { return m_code; }

private:
    InitErrorCode m_code;
};

} // namespace ppa3d::rhi

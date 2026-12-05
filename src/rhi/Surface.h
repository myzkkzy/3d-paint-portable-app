#pragma once

// 画面への表示先（surface）の抽象（#23、#24、#25）
//   viewport は Vulkan のヘッダを見られないので、ウィンドウのハンドルは void* で渡し、
//   バックエンド（rhi::vk::Surface）が実際の surface・swapchain・フレームの同期を持つ。

#include "core/Brush.h"
#include "core/Camera.h"

#include <cstdint>
#include <optional>

namespace ppa3d::rhi {

/// 描画先のウィンドウ（ネイティブのハンドル）
struct SurfaceDesc
{
    void* window = nullptr;   ///< Windows：HWND
    void* instance = nullptr; ///< Windows：ウィンドウを作ったモジュールの HINSTANCE
};

/// 色（リニア。ADR-012）。表示時に swapchain の sRGB 形式で変換される
struct Color
{
    float r = 0.0F;
    float g = 0.0F;
    float b = 0.0F;
    float a = 1.0F;
};

/// 1 フレームの描画内容
struct FrameDesc
{
    /// 描画先の大きさ（物理ピクセル）。surface が大きさを決めない環境で使う
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    /// 画面全体をこの色でクリアする
    Color clearColor;
    /// 描くときのカメラ（#33。viewport の操作で変わる）。縦横比は描画先の大きさから決める
    core::Camera camera;
    /// ブラシカーソル（#80、ADR-042。物理ピクセル）。描かなければ空
    std::optional<core::BrushCursor> brushCursor;
};

/// 1 フレームの結果（フレーム中の失敗は例外ではなく戻り値で返す）
enum class FrameResult : std::uint8_t {
    Presented, ///< 表示した
    Skipped,   ///< 描画先の大きさが 0（最小化中など）なので描かなかった
    OutOfDate, ///< 作り直してもまだ swapchain がウィンドウに合わなかった（リサイズの途中など）
    Failed,    ///< GPU のエラー（ログに理由を出す）
};

/// 画面への表示先（RAII）。実体はバックエンドの型
class Surface
{
public:
    Surface() = default;
    virtual ~Surface() = default;

    Surface(const Surface&) = delete;
    Surface& operator=(const Surface&) = delete;
    Surface(Surface&&) = delete;
    Surface& operator=(Surface&&) = delete;

    /// 1 フレーム描いて表示する。GPU の処理の完了は待たない（frames-in-flight）。
    /// 大きさが変わったときや swapchain が古くなったときは、中で作り直してから描く
    [[nodiscard]] virtual FrameResult renderFrame(const FrameDesc& frame) = 0;
};

} // namespace ppa3d::rhi

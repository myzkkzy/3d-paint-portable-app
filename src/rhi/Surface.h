#pragma once

// 画面への表示先（surface）の抽象（#23）
//   viewport は Vulkan のヘッダを見られないので、ウィンドウのハンドルは void* で渡し、
//   バックエンド（rhi::vk::Surface）が実際の surface を作る。

namespace p3d::rhi {

/// 描画先のウィンドウ（ネイティブのハンドル）
struct SurfaceDesc
{
    void* window = nullptr;   ///< Windows：HWND
    void* instance = nullptr; ///< Windows：ウィンドウを作ったモジュールの HINSTANCE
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
};

} // namespace p3d::rhi

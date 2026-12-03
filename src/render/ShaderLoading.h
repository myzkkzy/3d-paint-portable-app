#pragma once

// 起動時に読むシェーダー（#36）。読めなければ起動をやめる（ADR-019）

#include "rhi/Handle.h"

#include <filesystem>

namespace ppa3d::rhi {
class Device;
} // namespace ppa3d::rhi

namespace ppa3d::render {

/// path の .spv からシェーダーを作る。無い・壊れている・作れないときは rhi::InitError（ShaderLoadFailed）を投げる
[[nodiscard]] rhi::ShaderHandle loadShaderOrThrow(rhi::Device& device,
                                                  const std::filesystem::path& path);

} // namespace ppa3d::render

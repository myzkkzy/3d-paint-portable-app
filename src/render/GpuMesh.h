#pragma once

// GPU に送ったメッシュ（#82）。MeshRenderer が持ち、塗る処理（StrokePainter）も同じバッファで描く

#include "rhi/Handle.h"

#include <cstdint>
#include <vector>

namespace ppa3d::render {

/// 1 回の描画（Submesh 1 つ）
struct MeshDraw
{
    std::uint32_t firstIndex = 0;
    std::uint32_t indexCount = 0;
    /// Model::materials の番号
    std::uint32_t materialIndex = 0;
    /// UV が 0〜1 の外に出るか（テクスチャを繰り返して読む。#85）
    bool repeatsTexture = false;
};

/// GPU のバッファ。頂点は位置（binding 0）・法線（binding 1）・UV（binding 2）を別のバッファで持つ（ADR-026）
struct GpuMesh
{
    rhi::BufferHandle positions;
    rhi::BufferHandle normals;
    /// UV（モデルに無ければ 0 で埋める）
    rhi::BufferHandle uvs;
    rhi::BufferHandle indices;
    std::vector<MeshDraw> draws;
};

} // namespace ppa3d::render

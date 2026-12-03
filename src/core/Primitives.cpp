#include "core/Primitives.h"

#include "core/Mesh.h"

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>

namespace ppa3d::core {

namespace {

/// 立方体の 1 面：外向きの法線と、面の上の 2 方向 tangent・bitangent（tangent × bitangent = normal
/// なので、法線の側から見て c−t−b → c+t−b → c+t+b → c−t+b が反時計回り）
struct CubeFace
{
    const char* name;
    glm::vec3 normal;
    glm::vec3 tangent;
    glm::vec3 bitangent;
    glm::vec3 srgbColor;
};

constexpr std::size_t kCubeFaceCount = 6;
constexpr float kCubeHalfSize = 0.5F;
/// 1 面の 4 頂点を 2 つの三角形（どちらも反時計回り）にする並び
constexpr std::array<std::uint32_t, 6> kFaceCorners{0, 1, 2, 0, 2, 3};
/// 4 頂点の UV（左上原点。c−t−b が左下）
constexpr std::array<glm::vec2, 4> kFaceUvs{{{0, 1}, {1, 1}, {1, 0}, {0, 0}}};

/// sRGB（0〜1）→ リニア（IEC 61966-2-1。ADR-012）
float srgbToLinear(float value)
{
    constexpr float kLinearThreshold = 0.04045F;
    constexpr float kLinearScale = 12.92F;
    constexpr float kOffset = 0.055F;
    constexpr float kGamma = 2.4F;
    return value <= kLinearThreshold ? value / kLinearScale
                                     : std::pow((value + kOffset) / (1.0F + kOffset), kGamma);
}

glm::vec4 linearColor(const glm::vec3& srgb)
{
    return {srgbToLinear(srgb.r), srgbToLinear(srgb.g), srgbToLinear(srgb.b), 1.0F};
}

} // namespace

Model makeCubeModel()
{
    const std::array<CubeFace, kCubeFaceCount> faces{{
        {.name = "+X",
         .normal = {1, 0, 0},
         .tangent = {0, 0, -1},
         .bitangent = {0, 1, 0},
         .srgbColor = {0.937F, 0.325F, 0.314F}}, // 赤
        {.name = "-X",
         .normal = {-1, 0, 0},
         .tangent = {0, 0, 1},
         .bitangent = {0, 1, 0},
         .srgbColor = {0.302F, 0.800F, 0.820F}}, // 水色
        {.name = "+Y",
         .normal = {0, 1, 0},
         .tangent = {1, 0, 0},
         .bitangent = {0, 0, -1},
         .srgbColor = {0.400F, 0.733F, 0.416F}}, // 緑
        {.name = "-Y",
         .normal = {0, -1, 0},
         .tangent = {1, 0, 0},
         .bitangent = {0, 0, 1},
         .srgbColor = {0.671F, 0.278F, 0.737F}}, // 紫
        {.name = "+Z",
         .normal = {0, 0, 1},
         .tangent = {1, 0, 0},
         .bitangent = {0, 1, 0},
         .srgbColor = {0.259F, 0.647F, 0.961F}}, // 青
        {.name = "-Z",
         .normal = {0, 0, -1},
         .tangent = {-1, 0, 0},
         .bitangent = {0, 1, 0},
         .srgbColor = {1.000F, 0.835F, 0.310F}}, // 黄
    }};

    Model model;
    Mesh& mesh = model.mesh;
    const std::size_t vertex_total = faces.size() * kFaceUvs.size();
    mesh.positions.reserve(vertex_total);
    mesh.normals.reserve(vertex_total);
    mesh.uvs.reserve(vertex_total);
    mesh.indices.reserve(faces.size() * kFaceCorners.size());
    for (const CubeFace& face : faces) {
        const auto first_vertex = static_cast<std::uint32_t>(mesh.positions.size());
        const auto first_index = static_cast<std::uint32_t>(mesh.indices.size());
        const glm::vec3 center = face.normal * kCubeHalfSize;
        const glm::vec3 tangent = face.tangent * kCubeHalfSize;
        const glm::vec3 bitangent = face.bitangent * kCubeHalfSize;
        const std::array corners{center - tangent - bitangent,
                                 center + tangent - bitangent,
                                 center + tangent + bitangent,
                                 center - tangent + bitangent};
        for (std::size_t i = 0; i < corners.size(); ++i) {
            mesh.positions.push_back(corners.at(i));
            mesh.normals.push_back(face.normal);
            mesh.uvs.push_back(kFaceUvs.at(i));
        }
        for (const std::uint32_t corner : kFaceCorners) {
            mesh.indices.push_back(first_vertex + corner);
        }
        mesh.submeshes.push_back(
            Submesh{.firstIndex = first_index,
                    .indexCount = static_cast<std::uint32_t>(kFaceCorners.size()),
                    .materialIndex = static_cast<std::uint32_t>(model.materials.size())});
        model.materials.push_back(
            Material{.name = std::string(face.name), .baseColor = linearColor(face.srgbColor)});
    }
    return model;
}

} // namespace ppa3d::core

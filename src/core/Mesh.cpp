#include "core/Mesh.h"

#include <glm/common.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

#include <cstddef>
#include <cstdint>

namespace ppa3d::core {

Bounds computeBounds(const Mesh& mesh) noexcept
{
    if (mesh.positions.empty()) {
        return Bounds{};
    }
    Bounds bounds{.min = mesh.positions.front(), .max = mesh.positions.front()};
    for (const glm::vec3& position : mesh.positions) {
        bounds.min = glm::min(bounds.min, position);
        bounds.max = glm::max(bounds.max, position);
    }
    return bounds;
}

UvBounds computeUvBounds(const Mesh& mesh) noexcept
{
    if (mesh.uvs.empty()) {
        return UvBounds{};
    }
    UvBounds bounds{.min = mesh.uvs.front(), .max = mesh.uvs.front()};
    for (const glm::vec2& coordinate : mesh.uvs) {
        bounds.min = glm::min(bounds.min, coordinate);
        bounds.max = glm::max(bounds.max, coordinate);
    }
    return bounds;
}

bool isValid(const Model& model) noexcept
{
    const Mesh& mesh = model.mesh;
    const std::size_t vertex_count = mesh.positions.size();
    if (mesh.normals.size() != vertex_count || (mesh.hasUvs() && mesh.uvs.size() != vertex_count)
        || (mesh.hasTangents() && mesh.tangents.size() != vertex_count)
        || mesh.indices.size() % 3 != 0 || model.materials.empty()) {
        return false;
    }
    for (const std::uint32_t index : mesh.indices) {
        if (index >= vertex_count) {
            return false;
        }
    }
    // Submesh は indices を先頭から順に、隙間なく覆う
    std::size_t next = 0;
    for (const Submesh& submesh : mesh.submeshes) {
        if (submesh.firstIndex != next || submesh.indexCount % 3 != 0
            || submesh.materialIndex >= model.materials.size()) {
            return false;
        }
        next += submesh.indexCount;
    }
    return next == mesh.indices.size();
}

} // namespace ppa3d::core

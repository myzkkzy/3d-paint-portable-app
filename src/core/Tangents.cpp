#include "core/Tangents.h"

#include "core/Mesh.h"
#include "core/SpanAt.h"

#include <mikktspace.h>

#include <glm/geometric.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>
#include <vector>

namespace ppa3d::core {

namespace {

/// 三角形の角の数
constexpr int kCornersPerFace = 3;

/// MikkTSpace の結果がこれより短ければ、タンジェントが決まらなかったとみなす（結果は長さ 1）
constexpr float kMinTangentLength = 0.5F;

/// 代わりのタンジェントを作るとき、法線の x 成分がこれより小さければ x 軸から作る（平行に近い軸を避ける）
constexpr float kAxisChoiceLimit = 0.9F;

/// MikkTSpace のコールバックに渡すデータ（SMikkTSpaceContext::m_pUserData）
struct Context
{
    const Mesh* mesh = nullptr;
    /// 三角形の角ごとの結果（indices と同じ並び）
    std::vector<glm::vec4> cornerTangents;
};

Context& contextOf(const SMikkTSpaceContext* context)
{
    return *static_cast<Context*>(context->m_pUserData);
}

std::size_t cornerOf(int face, int corner)
{
    return (static_cast<std::size_t>(face) * kCornersPerFace) + static_cast<std::size_t>(corner);
}

std::uint32_t vertexOf(const SMikkTSpaceContext* context, int face, int corner)
{
    return contextOf(context).mesh->indices.at(cornerOf(face, corner));
}

int getNumFaces(const SMikkTSpaceContext* context)
{
    return static_cast<int>(contextOf(context).mesh->triangleCount());
}

int getNumVerticesOfFace(const SMikkTSpaceContext* /*context*/, const int /*face*/)
{
    return kCornersPerFace;
}

void writeVec3(float* out, const glm::vec3& value)
{
    const std::span<float, 3> values(out, 3);
    core::spanAt(values, 0) = value.x;
    core::spanAt(values, 1) = value.y;
    core::spanAt(values, 2) = value.z;
}

void getPosition(const SMikkTSpaceContext* context, float* out, const int face, const int corner)
{
    writeVec3(out, contextOf(context).mesh->positions.at(vertexOf(context, face, corner)));
}

void getNormal(const SMikkTSpaceContext* context, float* out, const int face, const int corner)
{
    writeVec3(out, contextOf(context).mesh->normals.at(vertexOf(context, face, corner)));
}

/// MikkTSpace は UV を左下原点（OpenGL・Blender）で扱う。Mesh の UV は左上原点なので v を反転して渡す。
/// 反転しないと w の符号が逆になり、法線マップの緑（上向き）が下を向く
void getTexCoord(const SMikkTSpaceContext* context, float* out, const int face, const int corner)
{
    const glm::vec2 tex_coord = contextOf(context).mesh->uvs.at(vertexOf(context, face, corner));
    const std::span<float, 2> values(out, 2);
    core::spanAt(values, 0) = tex_coord.x;
    core::spanAt(values, 1) = 1.0F - tex_coord.y;
}

void setTSpaceBasic(
    const SMikkTSpaceContext* context,
    const float* tangent,
    // NOLINTNEXTLINE(bugprone-easily-swappable-parameters): MikkTSpace のコールバックの形で決まっている
    const float sign,
    const int face,
    const int corner)
{
    const std::span<const float, 3> values(tangent, 3);
    glm::vec4& corner_tangent = contextOf(context).cornerTangents.at(cornerOf(face, corner));
    corner_tangent = glm::vec4(core::spanAt(values, 0),
                               core::spanAt(values, 1),
                               core::spanAt(values, 2),
                               sign);
}

/// 法線に直交する、適当な向きのタンジェント（タンジェントが決まらない頂点に使う）
glm::vec4 fallbackTangent(const glm::vec3& normal)
{
    const glm::vec3 axis = std::abs(normal.x) < kAxisChoiceLimit ? glm::vec3(1.0F, 0.0F, 0.0F)
                                                                 : glm::vec3(0.0F, 1.0F, 0.0F);
    const glm::vec3 tangent = glm::normalize(axis - (normal * glm::dot(normal, axis)));
    return {tangent, 1.0F};
}

bool isUsable(const glm::vec4& tangent)
{
    const glm::vec3 direction(tangent);
    return std::isfinite(direction.x) && std::isfinite(direction.y) && std::isfinite(direction.z)
           && glm::length(direction) > kMinTangentLength;
}

/// 頂点 vertex を、tangent だけを変えて複製し、その番号を返す
std::uint32_t duplicateVertex(Mesh& mesh, std::uint32_t vertex, const glm::vec4& tangent)
{
    const auto index = static_cast<std::uint32_t>(mesh.positions.size());
    const glm::vec3 position = mesh.positions.at(vertex);
    const glm::vec3 normal = mesh.normals.at(vertex);
    const glm::vec2 tex_coord = mesh.uvs.at(vertex);
    mesh.positions.push_back(position);
    mesh.normals.push_back(normal);
    mesh.uvs.push_back(tex_coord);
    mesh.tangents.push_back(tangent);
    return index;
}

/// 角ごとのタンジェントを頂点に移す。同じ頂点で違うタンジェントの角があれば、頂点を分ける
void assignTangents(Mesh& mesh, const std::vector<glm::vec4>& corner_tangents)
{
    const std::size_t vertex_count = mesh.positions.size();
    mesh.tangents.assign(vertex_count, glm::vec4(0.0F));
    // 頂点ごとに、これまでに使ったタンジェントと、それを持つ頂点の番号
    std::vector<std::vector<std::pair<glm::vec4, std::uint32_t>>> variants(vertex_count);
    for (std::size_t corner = 0; corner < mesh.indices.size(); ++corner) {
        const std::uint32_t vertex = mesh.indices.at(corner);
        const glm::vec4 tangent = isUsable(corner_tangents.at(corner))
                                      ? corner_tangents.at(corner)
                                      : fallbackTangent(mesh.normals.at(vertex));
        auto& used = variants.at(vertex);
        // MikkTSpace は同じ頂点・同じグループの角に同じ値を書くので、そのまま比べてよい
        const auto found = std::ranges::find_if(used, [&](const auto& variant) {
            return variant.first == tangent;
        });
        if (found != used.end()) {
            mesh.indices.at(corner) = found->second;
        } else if (used.empty()) {
            mesh.tangents.at(vertex) = tangent;
            used.emplace_back(tangent, vertex);
        } else {
            const std::uint32_t copy = duplicateVertex(mesh, vertex, tangent);
            used.emplace_back(tangent, copy);
            mesh.indices.at(corner) = copy;
        }
    }
    // どの三角形にも使われない頂点
    for (std::size_t vertex = 0; vertex < vertex_count; ++vertex) {
        if (variants.at(vertex).empty()) {
            mesh.tangents.at(vertex) = fallbackTangent(mesh.normals.at(vertex));
        }
    }
}

} // namespace

bool computeTangents(Mesh& mesh)
{
    mesh.tangents.clear();
    if (!mesh.hasUvs()) {
        return false;
    }

    Context data{.mesh = &mesh, .cornerTangents = std::vector<glm::vec4>(mesh.indices.size())};
    SMikkTSpaceInterface callbacks{};
    callbacks.m_getNumFaces = getNumFaces;
    callbacks.m_getNumVerticesOfFace = getNumVerticesOfFace;
    callbacks.m_getPosition = getPosition;
    callbacks.m_getNormal = getNormal;
    callbacks.m_getTexCoord = getTexCoord;
    callbacks.m_setTSpaceBasic = setTSpaceBasic;
    const SMikkTSpaceContext context{.m_pInterface = &callbacks, .m_pUserData = &data};
    if (genTangSpaceDefault(&context) == 0) {
        return false; // メモリが足りないときだけ失敗する
    }
    assignTangents(mesh, data.cornerTangents);
    return true;
}

} // namespace ppa3d::core

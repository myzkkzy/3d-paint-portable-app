#include "io/AssimpImporter.h"

#include "core/Log.h"
#include "core/Mesh.h"
#include "io/IImporter.h"

#include <assimp/Importer.hpp>
#include <assimp/material.h>
#include <assimp/mesh.h>
#include <assimp/postprocess.h>
#include <assimp/scene.h>
#include <assimp/types.h>

#include <glm/geometric.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <limits>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

namespace ppa3d::io {

namespace {

namespace log = core::log;

constexpr std::string_view kLogCategory = "io";

/// 受け付ける拡張子（小文字）。どの形式も同じ後処理・同じ変換を通す（#69）
constexpr std::array<std::string_view, 4> kSupportedExtensions{".gltf", ".glb", ".obj", ".fbx"};

/// assimp の後処理（ADR-026）
///   - Triangulate：多角形を三角形にする
///   - SortByPType：点・線を三角形と別のメッシュに分ける（変換のときに読み飛ばす）。
///     assimp に捨てさせると、点だけのファイルが「壊れたシーン」として失敗し、三角形が無いことと区別できない
///   - JoinIdenticalVertices：同じ頂点をまとめてインデックスを使う
///   - GenSmoothNormals：法線が無いメッシュだけに作る（あるものはそのまま）
///   - PreTransformVertices：ノードの変換を頂点に反映し、同じマテリアルのメッシュをまとめる
///   - FlipUVs：assimp は UV を左下原点で持つ（OBJ・FBX はもともと左下原点、glTF は読み込むときに直す）。
///     どの形式も左上原点（glTF・Vulkan と同じ）にそろえる
///   - ValidateDataStructure：壊れたデータを読み込みの失敗にする
constexpr unsigned int kPostProcess = aiProcess_Triangulate | aiProcess_SortByPType
                                      | aiProcess_JoinIdenticalVertices | aiProcess_GenSmoothNormals
                                      | aiProcess_PreTransformVertices | aiProcess_FlipUVs
                                      | aiProcess_ValidateDataStructure;

/// マテリアルの無いファイルで使うマテリアル
core::Material defaultMaterial()
{
    return core::Material{.name = "Default", .baseColor = glm::vec4(1.0F)};
}

/// 法線が作れなかった頂点に使う向き
constexpr glm::vec3 kFallbackNormal{0.0F, 1.0F, 0.0F};

std::string lowerExtension(const std::filesystem::path& path)
{
    std::string extension = path.extension().string();
    std::ranges::transform(extension, extension.begin(), [](char character) {
        return static_cast<char>(std::tolower(static_cast<unsigned char>(character)));
    });
    return extension;
}

/// assimp に渡すパス（UTF-8。assimp は Windows で UTF-8 を wide 文字に直して開く）
std::string utf8Path(const std::filesystem::path& path)
{
    const std::u8string text = path.u8string();
    return {text.begin(), text.end()};
}

core::Material convertMaterial(const aiMaterial& source)
{
    core::Material material;
    aiString name;
    if (source.Get(AI_MATKEY_NAME, name) == aiReturn_SUCCESS) {
        material.name = name.C_Str();
    }
    aiColor4D color;
    if (source.Get(AI_MATKEY_BASE_COLOR, color) == aiReturn_SUCCESS
        || source.Get(AI_MATKEY_COLOR_DIFFUSE, color) == aiReturn_SUCCESS) {
        material.baseColor = {color.r, color.g, color.b, color.a};
    }
    return material;
}

bool hasTriangles(const aiMesh& mesh)
{
    return (mesh.mPrimitiveTypes & aiPrimitiveType_TRIANGLE) != 0 && mesh.mNumFaces > 0;
}

/// assimp の配列を span で見る（ポインタと数の組を安全に扱う）
template<class T>
std::span<const T> view(const T* data, unsigned int count)
{
    return data == nullptr ? std::span<const T>{} : std::span<const T>(data, count);
}

glm::vec3 unitNormal(const aiVector3D& normal)
{
    const glm::vec3 value{normal.x, normal.y, normal.z};
    const float length = glm::length(value);
    return length > 0.0F ? value / length : kFallbackNormal;
}

/// メッシュのマテリアルの番号。範囲外なら 0 番のマテリアルで描く
std::uint32_t materialOf(const aiMesh& mesh, std::size_t material_count)
{
    return mesh.mMaterialIndex < material_count ? mesh.mMaterialIndex : 0;
}

/// source の三角形を mesh の後ろに足す（頂点の番号は base からずらす）
void appendMesh(const aiMesh& source, bool with_uvs, core::Mesh& mesh)
{
    const auto base = static_cast<std::uint32_t>(mesh.positions.size());
    const auto positions = view(source.mVertices, source.mNumVertices);
    const auto normals = view(source.mNormals, source.mNormals != nullptr ? source.mNumVertices : 0);
    const auto uvs = view(source.mTextureCoords[0],
                          source.mTextureCoords[0] != nullptr ? source.mNumVertices : 0);
    for (std::size_t i = 0; i < positions.size(); ++i) {
        const aiVector3D& position = positions[i];
        mesh.positions.emplace_back(position.x, position.y, position.z);
        mesh.normals.push_back(normals.empty() ? kFallbackNormal : unitNormal(normals[i]));
        if (with_uvs) {
            mesh.uvs.push_back(uvs.empty() ? glm::vec2(0.0F) : glm::vec2(uvs[i].x, uvs[i].y));
        }
    }
    for (const aiFace& face : view(source.mFaces, source.mNumFaces)) {
        if (face.mNumIndices != 3) {
            continue; // SortByPType で三角形と点・線は別のメッシュに分けてある
        }
        for (const unsigned int index : view(face.mIndices, face.mNumIndices)) {
            mesh.indices.push_back(base + index);
        }
    }
}

/// aiScene を core::Model に直す。メッシュはマテリアルの順に並べ、マテリアルごとに Submesh を作る
ImportResult convertScene(const aiScene& scene)
{
    const auto meshes = view(scene.mMeshes, scene.mNumMeshes);
    std::size_t vertex_total = 0;
    bool any_uvs = false;
    bool all_uvs = true;
    for (const aiMesh* source : meshes) {
        if (source == nullptr || !hasTriangles(*source)) {
            continue;
        }
        vertex_total += source->mNumVertices;
        const bool has_uvs = source->HasTextureCoords(0);
        any_uvs = any_uvs || has_uvs;
        all_uvs = all_uvs && has_uvs;
    }
    if (vertex_total == 0) {
        return ImportResult::failure(ImportErrorCode::NoTriangles, "the scene has no triangles");
    }
    if (vertex_total > std::numeric_limits<std::uint32_t>::max()) {
        return ImportResult::failure(ImportErrorCode::TooLarge,
                                     std::format("{} vertices exceed 32-bit indices", vertex_total));
    }
    if (any_uvs && !all_uvs) {
        log::warning(kLogCategory, "Some meshes have no UVs; their UVs are set to (0, 0)");
    }

    core::Model model;
    const auto source_materials = view(scene.mMaterials, scene.mNumMaterials);
    // マテリアルが 1 つも無いファイルでも、0 番（既定のマテリアル）があるものとして扱う
    const std::size_t material_count = std::max<std::size_t>(source_materials.size(), 1);

    core::Mesh& mesh = model.mesh;
    mesh.positions.reserve(vertex_total);
    mesh.normals.reserve(vertex_total);
    if (any_uvs) {
        mesh.uvs.reserve(vertex_total);
    }
    // 三角形が使うマテリアルだけを、ファイルの順に残す
    //   assimp の glTF の読み込みは、使われない既定のマテリアル（DefaultMaterial）を最後に足すため
    for (std::uint32_t material = 0; material < material_count; ++material) {
        const auto first = static_cast<std::uint32_t>(mesh.indices.size());
        for (const aiMesh* source : meshes) {
            if (source != nullptr && hasTriangles(*source)
                && materialOf(*source, material_count) == material) {
                appendMesh(*source, any_uvs, mesh);
            }
        }
        const auto count = static_cast<std::uint32_t>(mesh.indices.size()) - first;
        if (count == 0) {
            continue;
        }
        const aiMaterial* source_material = material < source_materials.size()
                                                ? source_materials[material]
                                                : nullptr;
        model.materials.push_back(source_material != nullptr ? convertMaterial(*source_material)
                                                             : defaultMaterial());
        mesh.submeshes.push_back(
            {.firstIndex = first,
             .indexCount = count,
             .materialIndex = static_cast<std::uint32_t>(model.materials.size() - 1)});
    }
    if (mesh.indices.empty()) {
        return ImportResult::failure(ImportErrorCode::NoTriangles, "the scene has no triangles");
    }
    return ImportResult::success(std::move(model));
}

} // namespace

bool AssimpImporter::canImport(const std::filesystem::path& path) const
{
    const std::string extension = lowerExtension(path);
    return std::ranges::find(kSupportedExtensions, extension) != kSupportedExtensions.end();
}

ImportResult AssimpImporter::importModel(const std::filesystem::path& path)
{
    const std::string display_path = utf8Path(path);
    if (!canImport(path)) {
        log::warning(kLogCategory, "Unsupported model format: {}", display_path);
        return ImportResult::failure(ImportErrorCode::UnsupportedFormat,
                                     std::format("unsupported extension '{}'",
                                                 lowerExtension(path)));
    }
    std::error_code error;
    if (!std::filesystem::is_regular_file(path, error)) {
        log::warning(kLogCategory, "Model file not found: {}", display_path);
        return ImportResult::failure(ImportErrorCode::FileNotFound, "the file does not exist");
    }

    Assimp::Importer importer;
    const aiScene* scene = importer.ReadFile(display_path, kPostProcess);
    if (scene == nullptr || (scene->mFlags & AI_SCENE_FLAGS_INCOMPLETE) != 0) {
        const std::string reason = importer.GetErrorString();
        log::warning(kLogCategory, "Failed to read model {}: {}", display_path, reason);
        return ImportResult::failure(ImportErrorCode::ParseFailed, reason);
    }

    ImportResult result = convertScene(*scene);
    if (!result.model) {
        log::warning(kLogCategory, "Cannot use model {}: {}", display_path, result.error.detail);
        return result;
    }
    const core::Mesh& mesh = result.model->mesh;
    log::info(kLogCategory,
              "Model loaded: {} ({} vertices, {} triangles, {} materials, {} submeshes, UVs {})",
              display_path,
              mesh.vertexCount(),
              mesh.triangleCount(),
              result.model->materials.size(),
              mesh.submeshes.size(),
              mesh.hasUvs() ? "yes" : "no");
    return result;
}

} // namespace ppa3d::io

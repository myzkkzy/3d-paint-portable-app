#include "io/AssimpImporter.h"

#include "core/Log.h"
#include "core/Mesh.h"
#include "core/PathText.h"
#include "core/SpanAt.h"
#include "core/Tangents.h"
#include "io/IImporter.h"

#include <assimp/Importer.hpp>
#include <assimp/config.h>
#include <assimp/material.h>
#include <assimp/matrix4x4.h>
#include <assimp/mesh.h>
#include <assimp/metadata.h>
#include <assimp/postprocess.h>
#include <assimp/scene.h>
#include <assimp/types.h>

#include <glm/ext/matrix_transform.hpp>
#include <glm/geometric.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <glm/mat3x3.hpp>
#include <glm/mat4x4.hpp>
#include <glm/matrix.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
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
#include <vector>

namespace ppa3d::io {

namespace {

namespace log = core::log;

constexpr std::string_view kLogCategory = "io";

/// 受け付ける拡張子（小文字）。どの形式も同じ後処理・同じ変換を通す（#69）
constexpr std::array<std::string_view, 4> kSupportedExtensions{".gltf", ".glb", ".obj", ".fbx"};

/// assimp の後処理（ADR-032。ADR-026 の決定を #70 で見直し、#71 で PreTransformVertices をやめた）
///   - Triangulate：多角形を三角形にする
///   - SortByPType：点・線を三角形と別のメッシュに分ける（変換のときに読み飛ばす）。
///     assimp に捨てさせると、点だけのファイルが「壊れたシーン」として失敗し、三角形が無いことと区別できない
///   - FindDegenerates：面積 0 の三角形を取り除く（kRemoveDegenerates。BVH・タンジェントの計算を壊すため）
///   - FindInvalidData：長さ 0 の法線や、すべて同じ値の UV など、使えない頂点の属性を取り除く
///   - RemoveComponent：使わない頂点の属性を捨てる（kRemovedComponents）。残すと、その違いで頂点が結合されない
///   - GenSmoothNormals：法線が無いメッシュだけに作る（あるものはそのまま）。kSmoothingAngle を超える角は残す
///   - JoinIdenticalVertices：位置・法線・UV がすべて同じ頂点だけをまとめる（UV の継ぎ目は分かれたまま）
///   - ImproveCacheLocality：GPU の頂点キャッシュに合わせて三角形を並べ替える（描画が速くなる）
///   - FlipUVs：assimp は UV を左下原点で持つ（OBJ・FBX はもともと左下原点、glTF は読み込むときに直す）。
///     どの形式も左上原点（glTF・Vulkan と同じ）にそろえる
///   - ValidateDataStructure：壊れたデータを読み込みの失敗にする
///   使わないもの：RemoveRedundantMaterials（マテリアルはテクスチャセットの単位なので、勝手にまとめない）、
///   CalcTangentSpace（MikkTSpace と違う。core::computeTangents で計算する。ADR-034）、GenUVCoords（UV が無ければ警告する。F-21）、
///   PreTransformVertices（鏡映の変換で面の向きを直さない。ノードの変換は collectInstances で反映する。ADR-033）
constexpr unsigned int kPostProcess = aiProcess_Triangulate | aiProcess_SortByPType
                                      | aiProcess_FindDegenerates | aiProcess_FindInvalidData
                                      | aiProcess_RemoveComponent | aiProcess_GenSmoothNormals
                                      | aiProcess_JoinIdenticalVertices
                                      | aiProcess_ImproveCacheLocality | aiProcess_FlipUVs
                                      | aiProcess_ValidateDataStructure;

/// 法線を作るとき、隣の面となめらかにつなぐ最大の角度（度）。立方体の 90 度の角は角として残す
constexpr float kSmoothingAngle = 80.0F;

/// FindDegenerates で見つけた面積 0 の三角形を、線・点に直さずに取り除く
constexpr bool kRemoveDegenerates = true;

/// RemoveComponent で捨てる頂点の属性。使うのは位置・法線・UV（チャンネル 0）だけ。
/// UV は 1〜6 番を捨てる（assimp のフラグは 32bit で、7 番を表すビットが無い。8 つ目の UV はまれ）
constexpr unsigned int kRemovedComponents = aiComponent_COLORS | aiComponent_TANGENTS_AND_BITANGENTS
                                            | aiComponent_BONEWEIGHTS | aiComponent_TEXCOORDSn(1u)
                                            | aiComponent_TEXCOORDSn(2u)
                                            | aiComponent_TEXCOORDSn(3u)
                                            | aiComponent_TEXCOORDSn(4u)
                                            | aiComponent_TEXCOORDSn(5u)
                                            | aiComponent_TEXCOORDSn(6u);

/// マテリアルの無いファイルで使うマテリアル
core::Material defaultMaterial()
{
    return core::Material{.name = "Default", .baseColor = glm::vec4(1.0F)};
}

/// FBX の UnitScaleFactor（1 単位が何 cm か）を m に直すための値
constexpr double kCentimetersPerMeter = 100.0;

/// 法線が作れなかった頂点に使う向き
constexpr glm::vec3 kFallbackNormal{0.0F, 1.0F, 0.0F};

std::string lowerExtension(const std::filesystem::path& path)
{
    std::string extension = core::toUtf8(path.extension());
    std::ranges::transform(extension, extension.begin(), [](char character) {
        return static_cast<char>(std::tolower(static_cast<unsigned char>(character)));
    });
    return extension;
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

glm::vec3 unitNormal(const glm::vec3& normal)
{
    const float length = glm::length(normal);
    return length > 0.0F ? normal / length : kFallbackNormal;
}

/// メッシュのマテリアルの番号。範囲外なら 0 番のマテリアルで描く
std::uint32_t materialOf(const aiMesh& mesh, std::size_t material_count)
{
    return mesh.mMaterialIndex < material_count ? mesh.mMaterialIndex : 0;
}

/// aiMatrix4x4（行優先、列ベクトルに掛ける）を glm::mat4（列優先）にする
glm::mat4 toGlm(const aiMatrix4x4& matrix)
{
    return glm::transpose(glm::make_mat4(&matrix.a1));
}

/// メッシュを 1 回使うこと。transform はメッシュの座標からアプリの座標（右手系・Y が上・m）への変換。
/// 同じメッシュを複数のノードが使えば、その数だけある
struct MeshInstance
{
    const aiMesh* mesh = nullptr;
    glm::mat4 transform{1.0F};
};

/// ノードの階層をたどり、三角形のあるメッシュの使用を集める（ADR-033）。
/// root_transform は根のノードの外側に掛ける変換（単位の換算）。深い階層でもスタックを使い切らないよう、再帰しない
std::vector<MeshInstance> collectInstances(const aiScene& scene, const glm::mat4& root_transform)
{
    std::vector<MeshInstance> instances;
    if (scene.mRootNode == nullptr) {
        return instances;
    }
    const auto meshes = view(scene.mMeshes, scene.mNumMeshes);
    std::vector<std::pair<const aiNode*, glm::mat4>> pending{
        {scene.mRootNode, root_transform * toGlm(scene.mRootNode->mTransformation)}};
    while (!pending.empty()) {
        const auto [node, transform] = pending.back();
        pending.pop_back();
        for (const unsigned int index : view(node->mMeshes, node->mNumMeshes)) {
            const aiMesh* mesh = index < meshes.size() ? core::spanAt(meshes, index) : nullptr;
            if (mesh != nullptr && hasTriangles(*mesh)) {
                instances.push_back({.mesh = mesh, .transform = transform});
            }
        }
        for (const aiNode* child : view(node->mChildren, node->mNumChildren)) {
            if (child != nullptr) {
                pending.emplace_back(child, transform * toGlm(child->mTransformation));
            }
        }
    }
    // 子を後ろから取り出すので、ファイルの順に近づけるために並びを戻す（結果の順は読み込みの度に同じ）
    std::ranges::reverse(instances);
    return instances;
}

/// instance の三角形を、変換を掛けて mesh の後ろに足す（頂点の番号は base からずらす）。
///   - 法線は逆転置行列で変換する（大きさの違う拡大・縮小でも面に垂直なまま）
///   - 変換が鏡映（行列式が負）なら、三角形の頂点の順を逆にして表の向き（反時計回り）を保つ
void appendInstance(const MeshInstance& instance, bool with_uvs, core::Mesh& mesh)
{
    const aiMesh& source = *instance.mesh;
    const glm::mat3 linear(instance.transform);
    const glm::mat3 normal_matrix = glm::transpose(glm::inverse(linear));
    const bool mirrored = glm::determinant(linear) < 0.0F;

    const auto base = static_cast<std::uint32_t>(mesh.positions.size());
    const auto positions = view(source.mVertices, source.mNumVertices);
    const auto normals = view(source.mNormals, source.mNormals != nullptr ? source.mNumVertices : 0);
    const auto uvs = view(source.mTextureCoords[0],
                          source.mTextureCoords[0] != nullptr ? source.mNumVertices : 0);
    for (std::size_t i = 0; i < positions.size(); ++i) {
        const aiVector3D& position = core::spanAt(positions, i);
        mesh.positions.emplace_back(instance.transform
                                    * glm::vec4(position.x, position.y, position.z, 1.0F));
        mesh.normals.push_back(normals.empty()
                                   ? kFallbackNormal
                                   : unitNormal(normal_matrix
                                                * glm::vec3(core::spanAt(normals, i).x,
                                                            core::spanAt(normals, i).y,
                                                            core::spanAt(normals, i).z)));
        if (with_uvs) {
            mesh.uvs.push_back(uvs.empty()
                                   ? glm::vec2(0.0F)
                                   : glm::vec2(core::spanAt(uvs, i).x, core::spanAt(uvs, i).y));
        }
    }
    for (const aiFace& face : view(source.mFaces, source.mNumFaces)) {
        if (face.mNumIndices != 3) {
            continue; // SortByPType で三角形と点・線は別のメッシュに分けてある
        }
        const auto corners = view(face.mIndices, face.mNumIndices);
        mesh.indices.push_back(base + core::spanAt(corners, 0));
        mesh.indices.push_back(base + core::spanAt(corners, mirrored ? 2 : 1));
        mesh.indices.push_back(base + core::spanAt(corners, mirrored ? 1 : 2));
    }
}

/// aiScene を core::Model に直す。メッシュの使用はマテリアルの順に並べ、マテリアルごとに Submesh を作る。
/// meters_per_unit はファイルの 1 単位が何 m か（ADR-033）
ImportResult convertScene(const aiScene& scene, float meters_per_unit)
{
    std::vector<MeshInstance> instances = collectInstances(scene,
                                                           glm::scale(glm::mat4(1.0F),
                                                                      glm::vec3(meters_per_unit)));
    // 大きさ 0 につぶれる変換（どこかの軸の拡大率が 0）のメッシュは、面が無く法線も変換できないので使わない。
    // 行列式の大きさで切ると、cm の単位と小さな拡大率が重なった正しいモデルまで捨てるので、
    // 逆行列（法線の変換）が作れないときだけ捨てる
    const auto collapsed = std::ranges::remove_if(instances, [](const MeshInstance& instance) {
        const float determinant = glm::determinant(glm::mat3(instance.transform));
        return !std::isfinite(1.0F / determinant);
    });
    if (!collapsed.empty()) {
        log::warning(kLogCategory,
                     "Skipped {} mesh instances with a zero-scale transform",
                     collapsed.size());
        instances.erase(collapsed.begin(), collapsed.end());
    }

    std::size_t vertex_total = 0;
    bool any_uvs = false;
    bool all_uvs = true;
    for (const MeshInstance& instance : instances) {
        vertex_total += instance.mesh->mNumVertices;
        const bool has_uvs = instance.mesh->HasTextureCoords(0);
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
        for (const MeshInstance& instance : instances) {
            if (materialOf(*instance.mesh, material_count) == material) {
                appendInstance(instance, any_uvs, mesh);
            }
        }
        const auto count = static_cast<std::uint32_t>(mesh.indices.size()) - first;
        if (count == 0) {
            continue;
        }
        const aiMaterial* source_material = material < source_materials.size()
                                                ? core::spanAt(source_materials, material)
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

/// ファイルの 1 単位が何 m か（ADR-033）
///   - FBX：GlobalSettings の UnitScaleFactor（1 単位が何 cm か）から求める。assimp は単位を換算しない
///   - glTF：仕様で m。OBJ：単位の情報が無いので m とみなす
///   軸の向き（Z-up など）は、assimp が FBX の GlobalSettings に従ってアプリの向きに直す
float metersPerUnit(const aiScene& scene, std::string_view extension)
{
    if (extension != ".fbx" || scene.mMetaData == nullptr) {
        return 1.0F;
    }
    double centimeters = 0.0;
    float centimeters_float = 0.0F;
    if (!scene.mMetaData->Get("UnitScaleFactor", centimeters)
        && scene.mMetaData->Get("UnitScaleFactor", centimeters_float)) {
        centimeters = centimeters_float;
    }
    if (!(centimeters > 0.0)) {
        log::warning(kLogCategory, "FBX UnitScaleFactor is missing or invalid; using 1 cm");
        centimeters = 1.0;
    }
    return static_cast<float>(centimeters / kCentimetersPerMeter);
}

} // namespace

bool AssimpImporter::canImport(const std::filesystem::path& path) const
{
    const std::string extension = lowerExtension(path);
    return std::ranges::find(kSupportedExtensions, extension) != kSupportedExtensions.end();
}

ImportResult AssimpImporter::importModel(const std::filesystem::path& path)
{
    // assimp に渡すパスにも使う（assimp は Windows で UTF-8 を wide 文字に直して開く）
    const std::string display_path = core::toUtf8(path);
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
    importer.SetPropertyFloat(AI_CONFIG_PP_GSN_MAX_SMOOTHING_ANGLE, kSmoothingAngle);
    importer.SetPropertyBool(AI_CONFIG_PP_FD_REMOVE, kRemoveDegenerates);
    // assimp は設定を int で持つ（ビットの並びはそのまま）
    importer.SetPropertyInteger(AI_CONFIG_PP_RVC_FLAGS, static_cast<int>(kRemovedComponents));
    const aiScene* scene = importer.ReadFile(display_path, kPostProcess);
    if (scene == nullptr || (scene->mFlags & AI_SCENE_FLAGS_INCOMPLETE) != 0) {
        const std::string reason = importer.GetErrorString();
        log::warning(kLogCategory, "Failed to read model {}: {}", display_path, reason);
        return ImportResult::failure(ImportErrorCode::ParseFailed, reason);
    }

    const float meters_per_unit = metersPerUnit(*scene, lowerExtension(path));
    ImportResult result = convertScene(*scene, meters_per_unit);
    if (!result.model) {
        log::warning(kLogCategory, "Cannot use model {}: {}", display_path, result.error.detail);
        return result;
    }
    // タンジェントはファイルにあっても使わず、MikkTSpace で計算し直す（変換を掛けた後の形に合わせる。ADR-034）
    core::computeTangents(result.model->mesh);
    const core::Mesh& mesh = result.model->mesh;
    log::info(kLogCategory,
              "Model loaded: {} ({} vertices, {} triangles, {} materials, {} submeshes, UVs {}, "
              "tangents {}, {} m per unit)",
              display_path,
              mesh.vertexCount(),
              mesh.triangleCount(),
              result.model->materials.size(),
              mesh.submeshes.size(),
              mesh.hasUvs() ? "yes" : "no",
              mesh.hasTangents() ? "yes" : "no",
              meters_per_unit);
    return result;
}

} // namespace ppa3d::io

// assimp でのモデルの読み込み（#32、#69、ADR-026）。GPU を使わないので CI でも実行する
//   テストモデルは assets/test/models/（.glb・.obj・.fbx は LFS）。
//   tools/test-models/make_gltf_models.py と make_obj_fbx_models.py で作る

#include "io/AssimpImporter.h"
#include "core/Mesh.h"
#include "io/IImporter.h"

#include <gtest/gtest.h>

#include <glm/geometric.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>

namespace {

using ppa3d::core::Model;
using ppa3d::io::AssimpImporter;
using ppa3d::io::ImportErrorCode;
using ppa3d::io::ImportResult;

constexpr float kTolerance = 1e-5F;

std::filesystem::path testModel(std::string_view name)
{
    return std::filesystem::path(PPA3D_TEST_ASSET_DIR) / "models" / name;
}

/// 読み込みに成功したモデルを取り出す（失敗したら例外にしてテストを失敗させる）
Model load(const std::filesystem::path& path)
{
    AssimpImporter importer;
    ImportResult result = importer.importModel(path);
    if (!result.model) {
        throw std::runtime_error("failed to import " + path.string() + ": " + result.error.detail);
    }
    return std::move(*result.model);
}

ImportErrorCode errorOf(const std::filesystem::path& path)
{
    AssimpImporter importer;
    const ImportResult result = importer.importModel(path);
    EXPECT_FALSE(result.model.has_value());
    return result.error.code;
}

/// position にある頂点の番号（無ければ std::nullopt）
std::optional<std::size_t> findVertex(const Model& model, const glm::vec3& position)
{
    for (std::size_t i = 0; i < model.mesh.positions.size(); ++i) {
        if (glm::length(model.mesh.positions[i] - position) < kTolerance) {
            return i;
        }
    }
    return std::nullopt;
}

/// テストごとの一時フォルダ（日本語を含む。ポータブル版を日本語のフォルダに置いた場合を想定）
class TempDir
{
public:
    TempDir()
        : m_path(std::filesystem::temp_directory_path() / std::filesystem::path(u8"ppa3d-読込テスト")
                 / ::testing::UnitTest::GetInstance()->current_test_info()->name())
    {
        std::error_code error;
        std::filesystem::remove_all(m_path, error);
        std::filesystem::create_directories(m_path);
    }
    ~TempDir()
    {
        std::error_code error;
        std::filesystem::remove_all(m_path.parent_path(), error);
    }
    TempDir(const TempDir&) = delete;
    TempDir& operator=(const TempDir&) = delete;
    TempDir(TempDir&&) = delete;
    TempDir& operator=(TempDir&&) = delete;

    [[nodiscard]] const std::filesystem::path& path() const { return m_path; }

private:
    std::filesystem::path m_path;
};

} // namespace

TEST(AssimpImporterTest, AcceptsGltfObjAndFbxExtensions)
{
    const AssimpImporter importer;
    EXPECT_TRUE(importer.canImport("model.gltf"));
    EXPECT_TRUE(importer.canImport("model.glb"));
    EXPECT_TRUE(importer.canImport("MODEL.GLB"));
    EXPECT_TRUE(importer.canImport("model.obj"));
    EXPECT_TRUE(importer.canImport("model.fbx"));
    EXPECT_TRUE(importer.canImport("MODEL.FBX"));
    EXPECT_FALSE(importer.canImport("model.mtl")); // OBJ のマテリアルは .obj から読む
    EXPECT_FALSE(importer.canImport("model.png"));
    EXPECT_FALSE(importer.canImport("model"));
}

TEST(AssimpImporterTest, SplitsSubmeshesByMaterialAndAppliesNodeTransforms)
{
    const Model model = load(testModel("two-materials.glb"));
    EXPECT_TRUE(ppa3d::core::isValid(model));
    EXPECT_EQ(model.mesh.vertexCount(), 6U);
    EXPECT_EQ(model.mesh.triangleCount(), 2U);

    ASSERT_EQ(model.materials.size(), 2U);
    EXPECT_EQ(model.materials[0].name, "Left");
    EXPECT_EQ(model.materials[1].name, "Right");
    EXPECT_NEAR(model.materials[1].baseColor.a, 0.5F, kTolerance);
    ASSERT_EQ(model.mesh.submeshes.size(), 2U);
    EXPECT_EQ(model.mesh.submeshes[0].materialIndex, 0U);
    EXPECT_EQ(model.mesh.submeshes[1].materialIndex, 1U);

    // 2 つ目の三角形はノードで x に +3 動かしてある
    const ppa3d::core::Bounds bounds = ppa3d::core::computeBounds(model.mesh);
    EXPECT_NEAR(bounds.min.x, 0.0F, kTolerance);
    EXPECT_NEAR(bounds.max.x, 4.0F, kTolerance);
    EXPECT_TRUE(findVertex(model, {3.0F, 0.0F, 0.0F}).has_value());
}

TEST(AssimpImporterTest, GeneratesNormalsWithoutUvs)
{
    const Model model = load(testModel("no-uv.glb"));
    EXPECT_TRUE(ppa3d::core::isValid(model));
    EXPECT_EQ(model.mesh.vertexCount(), 3U);
    EXPECT_FALSE(model.mesh.hasUvs());
    EXPECT_FALSE(model.materials.empty()); // マテリアルが無くても既定のものがある
    // 三角形 (0,0,0)・(1,0,0)・(0,0,-1) は反時計回りで +Y を向く
    for (const glm::vec3& normal : model.mesh.normals) {
        EXPECT_NEAR(normal.y, 1.0F, kTolerance);
    }
}

TEST(AssimpImporterTest, LoadsFromJapanesePath)
{
    const TempDir dir;
    const std::filesystem::path copy = dir.path() / std::filesystem::path(u8"モデル.glb");
    std::filesystem::copy_file(testModel("quad.glb"), copy);
    EXPECT_EQ(load(copy).mesh.vertexCount(), 4U);
}

TEST(AssimpImporterTest, ReportsErrors)
{
    const TempDir dir;
    EXPECT_EQ(errorOf(dir.path() / "missing.glb"), ImportErrorCode::FileNotFound);
    EXPECT_EQ(errorOf(testModel("quad.mtl")), ImportErrorCode::UnsupportedFormat);
    EXPECT_EQ(errorOf(testModel("points-only.glb")), ImportErrorCode::NoTriangles);

    const std::filesystem::path broken = dir.path() / "broken.glb";
    {
        std::ofstream output(broken, std::ios::binary);
        output << "this is not a glTF file";
    }
    EXPECT_EQ(errorOf(broken), ImportErrorCode::ParseFailed);
}

/// quad.glb と同じ正方形を OBJ・FBX で書いたもの（#69）。3 形式で同じ値になることを確かめる
class SameQuadInEachFormatTest : public ::testing::TestWithParam<std::string_view>
{};

TEST_P(SameQuadInEachFormatTest, LoadsSameQuadAsGltf)
{
    const Model model = load(testModel(GetParam()));
    EXPECT_TRUE(ppa3d::core::isValid(model));
    EXPECT_EQ(model.mesh.vertexCount(), 4U);
    EXPECT_EQ(model.mesh.triangleCount(), 2U);

    ASSERT_EQ(model.materials.size(), 1U);
    EXPECT_EQ(model.materials[0].name, "Red");
    EXPECT_NEAR(model.materials[0].baseColor.r, 1.0F, kTolerance);
    EXPECT_NEAR(model.materials[0].baseColor.g, 0.0F, kTolerance);
    EXPECT_NEAR(model.materials[0].baseColor.b, 0.0F, kTolerance);
    ASSERT_EQ(model.mesh.submeshes.size(), 1U);
    EXPECT_EQ(model.mesh.submeshes[0].indexCount, 6U);

    for (const glm::vec3& normal : model.mesh.normals) {
        EXPECT_NEAR(normal.z, 1.0F, kTolerance);
    }
}

TEST_P(SameQuadInEachFormatTest, KeepsUvOriginAtTopLeft)
{
    // OBJ・FBX の UV は左下原点。読み込むと glTF と同じ左上原点になる
    const Model model = load(testModel(GetParam()));
    ASSERT_TRUE(model.mesh.hasUvs());
    const std::optional<std::size_t> top_left = findVertex(model, {-1.0F, 1.0F, 0.0F});
    const std::optional<std::size_t> bottom_right = findVertex(model, {1.0F, -1.0F, 0.0F});
    if (!top_left || !bottom_right) {
        FAIL() << "the quad corners are missing";
    }
    EXPECT_NEAR(model.mesh.uvs[*top_left].x, 0.0F, kTolerance);
    EXPECT_NEAR(model.mesh.uvs[*top_left].y, 0.0F, kTolerance);
    EXPECT_NEAR(model.mesh.uvs[*bottom_right].x, 1.0F, kTolerance);
    EXPECT_NEAR(model.mesh.uvs[*bottom_right].y, 1.0F, kTolerance);
}

TEST_P(SameQuadInEachFormatTest, KeepsCounterClockwiseWinding)
{
    const Model model = load(testModel(GetParam()));
    const auto& mesh = model.mesh;
    // 正方形は +Z を向いているので、反時計回りの三角形の法線も +Z を向く
    for (std::size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
        const glm::vec3 first = mesh.positions.at(mesh.indices[i]);
        const glm::vec3 second = mesh.positions.at(mesh.indices[i + 1]);
        const glm::vec3 third = mesh.positions.at(mesh.indices[i + 2]);
        EXPECT_GT(glm::cross(second - first, third - first).z, 0.0F) << "triangle " << i / 3;
    }
}

INSTANTIATE_TEST_SUITE_P(Formats,
                         SameQuadInEachFormatTest,
                         ::testing::Values("quad.glb", "quad.obj", "quad.fbx"),
                         [](const ::testing::TestParamInfo<std::string_view>& info) {
                             std::string name(info.param);
                             std::ranges::replace(name, '.', '_');
                             return name;
                         });

TEST(AssimpImporterTest, LoadsObjAndFbxFromJapanesePath)
{
    // OBJ は同じフォルダの .mtl も読む。日本語のフォルダでもマテリアルまで読めることを確かめる
    const TempDir dir;
    for (const std::string_view name : {"quad.obj", "quad.mtl", "quad.fbx"}) {
        std::filesystem::copy_file(testModel(name), dir.path() / name);
    }
    const std::filesystem::path obj = dir.path() / std::filesystem::path(u8"モデル.obj");
    std::filesystem::rename(dir.path() / "quad.obj", obj);
    const Model from_obj = load(obj);
    EXPECT_EQ(from_obj.mesh.vertexCount(), 4U);
    ASSERT_EQ(from_obj.materials.size(), 1U);
    EXPECT_EQ(from_obj.materials[0].name, "Red");

    const std::filesystem::path fbx = dir.path() / std::filesystem::path(u8"モデル.fbx");
    std::filesystem::rename(dir.path() / "quad.fbx", fbx);
    EXPECT_EQ(load(fbx).mesh.vertexCount(), 4U);
}

TEST(AssimpImporterTest, ReportsBrokenObjAndFbx)
{
    const TempDir dir;
    for (const std::string_view name : {"broken.obj", "broken.fbx"}) {
        const std::filesystem::path broken = dir.path() / name;
        {
            std::ofstream output(broken, std::ios::binary);
            output << "this is not a model file";
        }
        EXPECT_EQ(errorOf(broken), ImportErrorCode::ParseFailed) << name;
    }
}

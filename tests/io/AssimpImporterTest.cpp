// assimp でのモデルの読み込み（#32、#69、#70、ADR-026、ADR-032）。GPU を使わないので CI でも実行する
//   テストモデルは assets/test/models/（.glb・.obj・.fbx は LFS）。
//   tools/test-models/make_gltf_models.py と make_obj_fbx_models.py で作る

#include "io/AssimpImporter.h"
#include "core/Mesh.h"
#include "io/IImporter.h"

#include <gtest/gtest.h>

#include <glm/geometric.hpp>
#include <glm/trigonometric.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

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

// 後処理（ADR-032、#70）

namespace {

/// two-quads-seam.obj の、つないだ辺（x = 0）での左右の UV の u
constexpr float kSeamLeftU = 0.4F;
constexpr float kSeamRightU = 0.6F;

/// つないだ辺（x = 0）にある三角形の角のうち、三角形のある側（左なら kSeamLeftU、右なら kSeamRightU）と
/// u が合わないものの数。頂点の結合で継ぎ目の UV が混ざると 0 でなくなる
std::size_t seamMismatches(const Model& model)
{
    const auto& mesh = model.mesh;
    std::size_t mismatches = 0;
    for (std::size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
        // 3 つの角の x の和の符号で、三角形が辺のどちら側にあるかを決める
        const float x_sum = (mesh.positions.at(mesh.indices[i]).x
                             + mesh.positions.at(mesh.indices[i + 1]).x
                             + mesh.positions.at(mesh.indices[i + 2]).x);
        const float expected_u = x_sum < 0.0F ? kSeamLeftU : kSeamRightU;
        for (std::size_t corner = i; corner < i + 3; ++corner) {
            const std::uint32_t index = mesh.indices[corner];
            if (std::abs(mesh.positions.at(index).x) < kTolerance
                && std::abs(mesh.uvs.at(index).x - expected_u) > kTolerance) {
                ++mismatches;
            }
        }
    }
    return mismatches;
}

/// 法線が軸の向きの単位ベクトルで、立方体（中心が原点）の外を向いているか
bool isOutwardAxisNormal(const glm::vec3& normal, const glm::vec3& position)
{
    const float largest = std::max({std::abs(normal.x), std::abs(normal.y), std::abs(normal.z)});
    return std::abs(glm::length(normal) - 1.0F) < kTolerance
           && std::abs(largest - 1.0F) < kTolerance && glm::dot(normal, position) > 0.0F;
}

} // namespace

TEST(AssimpImporterTest, JoinsIdenticalVerticesButKeepsUvSeams)
{
    // 同じ形で、つないだ辺の UV が分かれているもの（継ぎ目）と、つながっているもの
    const Model seam = load(testModel("two-quads-seam.obj"));
    const Model shared = load(testModel("two-quads-shared.obj"));
    EXPECT_EQ(seam.mesh.triangleCount(), 4U);
    EXPECT_EQ(shared.mesh.triangleCount(), 4U);
    // 継ぎ目の頂点は位置が同じでも UV が違うので、結合されずに分かれたまま
    EXPECT_EQ(seam.mesh.vertexCount(), 8U);
    EXPECT_EQ(shared.mesh.vertexCount(), 6U);
    // 左の三角形は u = 0.4、右の三角形は u = 0.6 の頂点を使ったまま
    EXPECT_EQ(seamMismatches(seam), 0U);
}

TEST(AssimpImporterTest, GeneratesHardNormalsAtSharpCorners)
{
    // 法線の無い立方体。90 度の角は法線をつなぐ角度（80 度）より大きいので、面ごとに頂点が分かれる
    const Model model = load(testModel("cube-no-normals.obj"));
    EXPECT_TRUE(ppa3d::core::isValid(model));
    EXPECT_EQ(model.mesh.triangleCount(), 12U);
    EXPECT_EQ(model.mesh.vertexCount(), 24U);
    for (std::size_t i = 0; i < model.mesh.positions.size(); ++i) {
        EXPECT_TRUE(isOutwardAxisNormal(model.mesh.normals[i], model.mesh.positions[i]))
            << "vertex " << i;
    }
}

TEST(AssimpImporterTest, GeneratesSmoothNormalsAtShallowFolds)
{
    // 30 度の折り目は、法線をつなぐ角度（80 度）より小さいので、折り目の頂点は共有されて法線が間の向きになる
    const Model model = load(testModel("two-quads-fold.obj"));
    EXPECT_EQ(model.mesh.triangleCount(), 4U);
    EXPECT_EQ(model.mesh.vertexCount(), 6U);
    const float cos_fold = std::cos(glm::radians(30.0F));
    std::size_t fold_vertices = 0;
    for (std::size_t i = 0; i < model.mesh.positions.size(); ++i) {
        if (std::abs(model.mesh.positions[i].x) < kTolerance) {
            ++fold_vertices;
            // 左の面（+Z）とも、右の面（30 度傾いた向き）とも違う、間の向き
            const glm::vec3& normal = model.mesh.normals[i];
            EXPECT_TRUE(normal.z < 1.0F - kTolerance && normal.z > cos_fold + kTolerance
                        && normal.x > 0.0F)
                << "vertex " << i;
        }
    }
    EXPECT_EQ(fold_vertices, 2U);
}

TEST(AssimpImporterTest, RemovesDegenerateTriangles)
{
    // 正方形（2 つの三角形）と、一直線に並んだ 3 点の三角形
    const Model model = load(testModel("degenerate.obj"));
    EXPECT_TRUE(ppa3d::core::isValid(model));
    EXPECT_EQ(model.mesh.triangleCount(), 2U);
    for (const std::uint32_t index : model.mesh.indices) {
        EXPECT_LE(model.mesh.positions.at(index).x, 1.0F + kTolerance);
    }
}

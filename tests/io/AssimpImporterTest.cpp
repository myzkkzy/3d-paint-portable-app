// assimp でのモデルの読み込み（#32、#69、#70、#71、#74、#75、ADR-026、ADR-032、ADR-033）。GPU を使わないので CI でも実行する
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
#include <glm/vec4.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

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

/// パラメータ（ファイル名）を、テストの名前に使える形にする（. と - を _ にする）
std::string testParamName(const ::testing::TestParamInfo<std::string_view>& info)
{
    std::string name(info.param);
    std::ranges::replace_if(name, [](char letter) { return letter == '.' || letter == '-'; }, '_');
    return name;
}

/// position にある頂点の番号（無ければ std::nullopt）
std::optional<std::size_t> findVertex(const Model& model, const glm::vec3& position)
{
    for (std::size_t i = 0; i < model.mesh.positions.size(); ++i) {
        if (glm::length(model.mesh.positions.at(i) - position) < kTolerance) {
            return i;
        }
    }
    return std::nullopt;
}

/// テストごとの一時フォルダ（日本語を含む。ポータブル版を日本語のフォルダに置いた場合を想定）
/// 今のテストの名前（スイート名.テスト名。/ は _ にする）。一時フォルダの名前に使い、
/// ctest が並列に実行しても、ほかのテストのフォルダとぶつからないようにする
std::string currentTestName()
{
    const ::testing::TestInfo* info = ::testing::UnitTest::GetInstance()->current_test_info();
    std::string name = std::string(info->test_suite_name()) + "." + info->name();
    std::ranges::replace(name, '/', '_');
    return name;
}

class TempDir
{
public:
    TempDir()
        : m_path(std::filesystem::temp_directory_path()
                 / (std::filesystem::path(u8"ppa3d-読込テスト-") += currentTestName()))
    {
        std::error_code error;
        std::filesystem::remove_all(m_path, error);
        std::filesystem::create_directories(m_path);
    }
    ~TempDir()
    {
        try {
            std::error_code error;
            std::filesystem::remove_all(m_path, error);
            // NOLINTNEXTLINE(bugprone-empty-catch): デストラクタから例外を出さない。消せなくてもテストは続ける
        } catch (...) {
        }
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
    EXPECT_EQ(model.materials.at(0).name, "Left");
    EXPECT_EQ(model.materials.at(1).name, "Right");
    EXPECT_NEAR(model.materials.at(1).baseColor.a, 0.5F, kTolerance);
    ASSERT_EQ(model.mesh.submeshes.size(), 2U);
    EXPECT_EQ(model.mesh.submeshes.at(0).materialIndex, 0U);
    EXPECT_EQ(model.mesh.submeshes.at(1).materialIndex, 1U);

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
    EXPECT_FALSE(model.mesh.hasTangents()); // UV が無ければタンジェントも無い（ADR-034）
    EXPECT_FALSE(model.materials.empty());  // マテリアルが無くても既定のものがある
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
    // 拡張子に、Windows の言語別の文字コードで表せない文字があっても落ちない
    EXPECT_EQ(errorOf(dir.path() / std::filesystem::path(u8"モデル.한글")),
              ImportErrorCode::UnsupportedFormat);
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
    EXPECT_EQ(model.materials.at(0).name, "Red");
    EXPECT_NEAR(model.materials.at(0).baseColor.r, 1.0F, kTolerance);
    EXPECT_NEAR(model.materials.at(0).baseColor.g, 0.0F, kTolerance);
    EXPECT_NEAR(model.materials.at(0).baseColor.b, 0.0F, kTolerance);
    ASSERT_EQ(model.mesh.submeshes.size(), 1U);
    EXPECT_EQ(model.mesh.submeshes.at(0).indexCount, 6U);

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
    EXPECT_NEAR(model.mesh.uvs.at(*top_left).x, 0.0F, kTolerance);
    EXPECT_NEAR(model.mesh.uvs.at(*top_left).y, 0.0F, kTolerance);
    EXPECT_NEAR(model.mesh.uvs.at(*bottom_right).x, 1.0F, kTolerance);
    EXPECT_NEAR(model.mesh.uvs.at(*bottom_right).y, 1.0F, kTolerance);
}

TEST_P(SameQuadInEachFormatTest, ComputesTangentsAlongUvs)
{
    // U は +x に増え、テクスチャの上は +y（ADR-034）。どの形式でも同じタンジェントになる
    const Model model = load(testModel(GetParam()));
    const auto& mesh = model.mesh;
    ASSERT_TRUE(mesh.hasTangents());
    EXPECT_TRUE(ppa3d::core::isValid(model));
    for (const glm::vec4& tangent : mesh.tangents) {
        EXPECT_NEAR(tangent.x, 1.0F, kTolerance);
        EXPECT_NEAR(tangent.y, 0.0F, kTolerance);
        EXPECT_NEAR(tangent.z, 0.0F, kTolerance);
        EXPECT_EQ(tangent.w, 1.0F);
    }
}

TEST_P(SameQuadInEachFormatTest, KeepsCounterClockwiseWinding)
{
    const Model model = load(testModel(GetParam()));
    const auto& mesh = model.mesh;
    // 正方形は +Z を向いているので、反時計回りの三角形の法線も +Z を向く
    for (std::size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
        const glm::vec3 first = mesh.positions.at(mesh.indices.at(i));
        const glm::vec3 second = mesh.positions.at(mesh.indices.at(i + 1));
        const glm::vec3 third = mesh.positions.at(mesh.indices.at(i + 2));
        EXPECT_GT(glm::cross(second - first, third - first).z, 0.0F) << "triangle " << i / 3;
    }
}

INSTANTIATE_TEST_SUITE_P(Formats,
                         SameQuadInEachFormatTest,
                         ::testing::Values("quad.glb", "quad.obj", "quad.fbx", "quad-zup-cm.fbx"),
                         testParamName);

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
    EXPECT_EQ(from_obj.materials.at(0).name, "Red");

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
        const float x_sum = (mesh.positions.at(mesh.indices.at(i)).x
                             + mesh.positions.at(mesh.indices.at(i + 1)).x
                             + mesh.positions.at(mesh.indices.at(i + 2)).x);
        const float expected_u = x_sum < 0.0F ? kSeamLeftU : kSeamRightU;
        for (std::size_t corner = i; corner < i + 3; ++corner) {
            const std::uint32_t index = mesh.indices.at(corner);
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
        EXPECT_TRUE(isOutwardAxisNormal(model.mesh.normals.at(i), model.mesh.positions.at(i)))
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
        if (std::abs(model.mesh.positions.at(i).x) < kTolerance) {
            ++fold_vertices;
            // 左の面（+Z）とも、右の面（30 度傾いた向き）とも違う、間の向き
            const glm::vec3& normal = model.mesh.normals.at(i);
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

// 座標系・単位・ノードの変換（ADR-033、#71）

namespace {

/// 位置の比べ方の許容誤差（cm から m への換算などで丸めが入る）
constexpr float kPositionTolerance = 1e-4F;

/// 軸ごとに長さの違う四面体（tools/test-models の TETRA_POSITIONS。アプリの座標、m）
constexpr std::array<glm::vec3, 4> kTetraPositions{glm::vec3{0.0F, 0.0F, 0.0F},
                                                   glm::vec3{1.0F, 0.0F, 0.0F},
                                                   glm::vec3{0.0F, 2.0F, 0.0F},
                                                   glm::vec3{0.0F, 0.0F, 3.0F}};

/// model の頂点の位置が expected のどれかと一致し、expected のすべてが使われているか
bool hasSamePositions(const Model& model, std::span<const glm::vec3> expected)
{
    const auto near = [](const glm::vec3& first, const glm::vec3& second) {
        return glm::length(first - second) < kPositionTolerance;
    };
    const auto is_expected = [&](const glm::vec3& position) {
        return std::ranges::any_of(expected,
                                   [&](const glm::vec3& wanted) { return near(position, wanted); });
    };
    const auto is_used = [&](const glm::vec3& wanted) {
        return std::ranges::any_of(model.mesh.positions, [&](const glm::vec3& position) {
            return near(position, wanted);
        });
    };
    return std::ranges::all_of(model.mesh.positions, is_expected)
           && std::ranges::all_of(expected, is_used);
}

/// 外を向いていない三角形の面・法線の数（凸な形のモデル用）。
/// 三角形の中心から見て、形の中心と反対の側を向いていれば外向き
std::size_t inwardFacesAndNormals(const Model& model)
{
    const auto& mesh = model.mesh;
    glm::vec3 center(0.0F);
    for (const glm::vec3& position : mesh.positions) {
        center += position;
    }
    center /= static_cast<float>(mesh.positions.size());

    std::size_t inward = 0;
    for (std::size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
        const glm::vec3& first = mesh.positions.at(mesh.indices.at(i));
        const glm::vec3& second = mesh.positions.at(mesh.indices.at(i + 1));
        const glm::vec3& third = mesh.positions.at(mesh.indices.at(i + 2));
        const glm::vec3 outward = (first + second + third) / 3.0F - center;
        if (glm::dot(glm::cross(second - first, third - first), outward) <= 0.0F) {
            ++inward; // 面の向き（反時計回りが表）
        }
        for (std::size_t corner = i; corner < i + 3; ++corner) {
            if (glm::dot(mesh.normals.at(mesh.indices.at(corner)), outward) <= 0.0F) {
                ++inward; // 法線
            }
        }
    }
    return inward;
}

} // namespace

/// 同じ四面体を、FBX の軸の向き・単位・右手系／左手系を変えて書いたもの
class SameTetraInEachFbxSettingTest : public ::testing::TestWithParam<std::string_view>
{};

TEST_P(SameTetraInEachFbxSettingTest, LoadsSameTetraFacingOutward)
{
    const Model model = load(testModel(GetParam()));
    EXPECT_TRUE(ppa3d::core::isValid(model));
    EXPECT_EQ(model.mesh.triangleCount(), 4U);
    // 軸の向きと単位（cm → m）がそろい、アプリの座標で同じ位置になる
    EXPECT_TRUE(hasSamePositions(model, kTetraPositions));
    // 左手系のファイルでも、面と法線が外を向く（法線の無いファイルで作った法線も）
    EXPECT_EQ(inwardFacesAndNormals(model), 0U);
}

INSTANTIATE_TEST_SUITE_P(Settings,
                         SameTetraInEachFbxSettingTest,
                         ::testing::Values("tetra-yup-m.fbx",
                                           "tetra-zup-cm.fbx",
                                           "tetra-left-handed.fbx",
                                           "tetra-left-handed-no-normals.fbx"),
                         testParamName);

TEST(AssimpImporterTest, AppliesNestedNodeTransforms)
{
    // 子は x に +1、親は y 軸で 90 度回して 2 倍：(x, y, z) → 2 × (z, y, -(x + 1))
    const Model model = load(testModel("nested-nodes.glb"));
    const std::vector<glm::vec3> expected{{0.0F, 0.0F, -2.0F},
                                          {0.0F, 0.0F, -4.0F},
                                          {0.0F, 4.0F, -2.0F},
                                          {6.0F, 0.0F, -2.0F}};
    EXPECT_TRUE(hasSamePositions(model, expected));
    EXPECT_EQ(inwardFacesAndNormals(model), 0U);
}

TEST(AssimpImporterTest, KeepsFacesOutwardUnderMirroredNodes)
{
    // x を反転するノード（scale = (-1, 1, 1)）。法線があってもなくても、面と法線は外を向く
    const std::vector<glm::vec3> expected{{0.0F, 0.0F, 0.0F},
                                          {-1.0F, 0.0F, 0.0F},
                                          {0.0F, 2.0F, 0.0F},
                                          {0.0F, 0.0F, 3.0F}};
    for (const std::string_view name : {"mirrored-node.glb", "mirrored-node-no-normals.glb"}) {
        const Model model = load(testModel(name));
        EXPECT_TRUE(hasSamePositions(model, expected)) << name;
        EXPECT_EQ(inwardFacesAndNormals(model), 0U) << name;
    }
}

TEST(AssimpImporterTest, KeepsTinyScaleNodesAndSkipsCollapsedNodes)
{
    // 1e-5 倍のノード（行列式 1e-15）は使い、y を 0 につぶすノードは面が無いので使わない
    const Model model = load(testModel("scaled-nodes.glb"));
    EXPECT_TRUE(ppa3d::core::isValid(model));
    EXPECT_EQ(model.mesh.triangleCount(), 4U);
    constexpr float kTinyScale = 1e-5F;
    std::array<glm::vec3, kTetraPositions.size()> expected{};
    std::ranges::transform(kTetraPositions, expected.begin(), [](const glm::vec3& position) {
        return position * kTinyScale;
    });
    for (const glm::vec3& position : model.mesh.positions) {
        const bool found = std::ranges::any_of(expected, [&](const glm::vec3& wanted) {
            return glm::length(position - wanted) < kTinyScale * kPositionTolerance;
        });
        EXPECT_TRUE(found) << position.x << ", " << position.y << ", " << position.z;
    }
    EXPECT_EQ(inwardFacesAndNormals(model), 0U);
}

TEST(AssimpImporterTest, ComputesTangentsAfterMirroredNodeTransform)
{
    // quad.glb を x で反転するノード。タンジェントはノードの変換を掛けた後の形で計算する：
    // U は -x に増え、テクスチャの上は +y のままなので、w が -1 になる（ADR-034）
    const Model model = load(testModel("mirrored-quad.glb"));
    const auto& mesh = model.mesh;
    ASSERT_TRUE(mesh.hasTangents());
    EXPECT_TRUE(ppa3d::core::isValid(model));
    for (std::size_t vertex = 0; vertex < mesh.vertexCount(); ++vertex) {
        const glm::vec4& tangent = mesh.tangents.at(vertex);
        EXPECT_NEAR(tangent.x, -1.0F, kTolerance) << vertex;
        EXPECT_EQ(tangent.w, -1.0F) << vertex;
        const glm::vec3 bitangent = tangent.w
                                    * glm::cross(mesh.normals.at(vertex), glm::vec3(tangent));
        EXPECT_NEAR(bitangent.y, 1.0F, kTolerance) << vertex;
    }
}

namespace {

/// submesh の三角形の頂点の x の範囲
struct XRange
{
    float min = 0.0F;
    float max = 0.0F;
};

XRange xRangeOf(const Model& model, const ppa3d::core::Submesh& submesh)
{
    const auto indices = std::span(model.mesh.indices)
                             .subspan(submesh.firstIndex, submesh.indexCount);
    XRange range{.min = model.mesh.positions.at(indices.front()).x,
                 .max = model.mesh.positions.at(indices.front()).x};
    for (const std::uint32_t index : indices) {
        range.min = std::min(range.min, model.mesh.positions.at(index).x);
        range.max = std::max(range.max, model.mesh.positions.at(index).x);
    }
    return range;
}

void expectColor(const ppa3d::core::Material& material, const glm::vec3& color)
{
    EXPECT_NEAR(material.baseColor.r, color.r, kTolerance) << material.name;
    EXPECT_NEAR(material.baseColor.g, color.g, kTolerance) << material.name;
    EXPECT_NEAR(material.baseColor.b, color.b, kTolerance) << material.name;
}

constexpr glm::vec3 kGreen{0.0F, 1.0F, 0.0F};
constexpr glm::vec3 kBlue{0.0F, 0.0F, 1.0F};

} // namespace

/// x = 0 でつないだ 2 枚の正方形で、左は Left（緑）、右は Right（青）。
/// マテリアルの一覧には、どの面も使わない Unused が間にある（#74、ADR-026）。
///   - glTF：1 つのメッシュの中の 2 つの primitive（Blender で複数のマテリアルを付けて書き出した形）
///   - OBJ：usemtl で分けた面
///   - FBX：1 つのメッシュで、面ごとにマテリアルを変えたもの
class SplitByMaterialInEachFormatTest : public ::testing::TestWithParam<std::string_view>
{};

TEST_P(SplitByMaterialInEachFormatTest, KeepsUsedMaterialsInFileOrder)
{
    const Model model = load(testModel(GetParam()));
    EXPECT_TRUE(ppa3d::core::isValid(model));
    EXPECT_EQ(model.mesh.triangleCount(), 4U);

    ASSERT_EQ(model.materials.size(), 2U); // Unused は残さない
    EXPECT_EQ(model.materials.at(0).name, "Left");
    expectColor(model.materials.at(0), kGreen);
    EXPECT_EQ(model.materials.at(1).name, "Right");
    expectColor(model.materials.at(1), kBlue);
}

/// 区分 index が、マテリアル index を使う正方形 1 枚（三角形 2 つ）であること。
/// 左（0 番、Left）は x が -1〜0、右（1 番、Right）は x が 0〜1
void expectQuadSubmesh(const Model& model, std::uint32_t index)
{
    const ppa3d::core::Submesh& submesh = model.mesh.submeshes.at(index);
    EXPECT_EQ(submesh.materialIndex, index);
    EXPECT_EQ(submesh.indexCount, 6U);
    const float expected_min = index == 0 ? -1.0F : 0.0F;
    const XRange range = xRangeOf(model, submesh);
    EXPECT_NEAR(range.min, expected_min, kTolerance) << index;
    EXPECT_NEAR(range.max, expected_min + 1.0F, kTolerance) << index;
}

TEST_P(SplitByMaterialInEachFormatTest, SplitsTrianglesBySubmesh)
{
    // 左（Left）の区分は左の正方形、右（Right）の区分は右の正方形の三角形だけを持つ
    const Model model = load(testModel(GetParam()));
    ASSERT_EQ(model.mesh.submeshes.size(), 2U);
    expectQuadSubmesh(model, 0);
    expectQuadSubmesh(model, 1);
}

INSTANTIATE_TEST_SUITE_P(Formats,
                         SplitByMaterialInEachFormatTest,
                         ::testing::Values("multi-primitive.glb",
                                           "two-quads-materials.obj",
                                           "two-quads-materials.fbx"),
                         testParamName);

TEST(AssimpImporterTest, MergesMeshesWithSameMaterialIntoOneSubmesh)
{
    // 左と上（左をノードで y に +2 動かしたもの）が Shared、右が Other を使う
    const Model model = load(testModel("shared-material.glb"));
    EXPECT_TRUE(ppa3d::core::isValid(model));
    ASSERT_EQ(model.materials.size(), 2U);
    EXPECT_EQ(model.materials.at(0).name, "Shared");
    EXPECT_EQ(model.materials.at(1).name, "Other");
    ASSERT_EQ(model.mesh.submeshes.size(), 2U);
    EXPECT_EQ(model.mesh.submeshes.at(0).indexCount, 12U);
    EXPECT_EQ(model.mesh.submeshes.at(1).indexCount, 6U);
    const XRange shared = xRangeOf(model, model.mesh.submeshes.at(0));
    EXPECT_NEAR(shared.max, 0.0F, kTolerance);
    EXPECT_TRUE(findVertex(model, {-1.0F, 3.0F, 0.0F}).has_value()); // 上の正方形の左上
}

TEST(AssimpImporterTest, GivesObjFacesBeforeFirstUsemtlThatMaterial)
{
    // 最初の usemtl より前の面（左）は、assimp が、その後の最初の usemtl のマテリアル（Right）にまとめる。
    // assimp の動きをそのまま使う（assimp を更新して変わったら、このテストで気付く）
    const Model model = load(testModel("default-material.obj"));
    EXPECT_TRUE(ppa3d::core::isValid(model));
    ASSERT_EQ(model.materials.size(), 1U);
    EXPECT_EQ(model.materials.at(0).name, "Right");
    expectColor(model.materials.at(0), kBlue);
    ASSERT_EQ(model.mesh.submeshes.size(), 1U);
    EXPECT_EQ(model.mesh.submeshes.at(0).indexCount, 12U);
}

namespace {

/// 頂点の属性をまとめたもの（形式ごとに並びが違っても比べられるように）
struct VertexData
{
    glm::vec3 position;
    glm::vec3 normal;
    glm::vec2 uv;
    glm::vec4 tangent;
};

std::vector<VertexData> verticesOf(const Model& model)
{
    const auto& mesh = model.mesh;
    std::vector<VertexData> vertices;
    vertices.reserve(mesh.vertexCount());
    for (std::size_t i = 0; i < mesh.vertexCount(); ++i) {
        vertices.push_back({.position = mesh.positions.at(i),
                            .normal = mesh.normals.at(i),
                            .uv = mesh.uvs.at(i),
                            .tangent = mesh.tangents.at(i)});
    }
    return vertices;
}

bool isSameVertex(const VertexData& lhs, const VertexData& rhs)
{
    return glm::length(lhs.position - rhs.position) < kTolerance
           && glm::length(lhs.normal - rhs.normal) < kTolerance
           && glm::length(lhs.uv - rhs.uv) < kTolerance
           && glm::length(lhs.tangent - rhs.tangent) < kTolerance;
}

/// expected のどの頂点にも、actual に同じ頂点が 1 つずつある（並びは問わない）。見つからない頂点の数を返す
std::size_t unmatchedVertices(const Model& expected, const Model& actual)
{
    const std::vector<VertexData> wanted = verticesOf(expected);
    std::vector<VertexData> remaining = verticesOf(actual);
    std::size_t unmatched = 0;
    for (const VertexData& vertex : wanted) {
        const auto found = std::ranges::find_if(remaining, [&](const VertexData& candidate) {
            return isSameVertex(vertex, candidate);
        });
        if (found == remaining.end()) {
            ++unmatched;
        } else {
            remaining.erase(found);
        }
    }
    return unmatched;
}

} // namespace

/// 色付きの直方体（#75）を OBJ・FBX（Y-up・m と Z-up・cm）で書いたもの。glTF と同じモデルになることを確かめる。
/// 描いた見た目は tests/render/OffscreenMeshTest.cpp で基準画像と比べる
class SameCuboidInEachFormatTest : public ::testing::TestWithParam<std::string_view>
{};

TEST_P(SameCuboidInEachFormatTest, HasSameMaterialsAndSubmeshesAsGltf)
{
    const Model gltf = load(testModel("color-cuboid.glb"));
    const Model model = load(testModel(GetParam()));
    EXPECT_TRUE(ppa3d::core::isValid(model));
    EXPECT_EQ(model.mesh.vertexCount(), gltf.mesh.vertexCount());
    EXPECT_EQ(model.mesh.triangleCount(), gltf.mesh.triangleCount());

    // Red・Green・Blue・Gray の 4 つ。Gray は 3 つの面（OBJ では 3 か所の usemtl）が 1 つの区分にまとまる。
    // 並びは形式で違うことがあるので（FBX は面が最初に使った順）、名前で突き合わせる
    ASSERT_EQ(model.materials.size(), gltf.materials.size());
    ASSERT_EQ(model.mesh.submeshes.size(), gltf.mesh.submeshes.size());
    for (const ppa3d::core::Submesh& expected : gltf.mesh.submeshes) {
        const ppa3d::core::Material& material = gltf.materials.at(expected.materialIndex);
        const auto found = std::ranges::find_if(model.mesh.submeshes, [&](const auto& submesh) {
            return model.materials.at(submesh.materialIndex).name == material.name;
        });
        ASSERT_NE(found, model.mesh.submeshes.end()) << material.name;
        expectColor(model.materials.at(found->materialIndex), glm::vec3(material.baseColor));
        EXPECT_EQ(found->indexCount, expected.indexCount) << material.name;
    }
}

TEST_P(SameCuboidInEachFormatTest, HasSameVerticesAsGltf)
{
    // 位置・法線・UV・タンジェントが同じ頂点が、1 つずつある（並びは形式で違ってよい）
    const Model gltf = load(testModel("color-cuboid.glb"));
    const Model model = load(testModel(GetParam()));
    ASSERT_EQ(gltf.mesh.vertexCount(), 24U); // 6 面 × 4 頂点（角で法線・UV が分かれる）
    ASSERT_EQ(model.mesh.vertexCount(), gltf.mesh.vertexCount());
    ASSERT_TRUE(model.mesh.hasUvs());
    ASSERT_TRUE(model.mesh.hasTangents());
    EXPECT_EQ(unmatchedVertices(gltf, model), 0U);
    EXPECT_EQ(inwardFacesAndNormals(model), 0U);
}

INSTANTIATE_TEST_SUITE_P(Formats,
                         SameCuboidInEachFormatTest,
                         ::testing::Values("color-cuboid.obj",
                                           "color-cuboid.fbx",
                                           "color-cuboid-zup-cm.fbx"),
                         testParamName);

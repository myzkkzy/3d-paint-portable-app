// ビューポートのライティング（#107、ADR-073）。HDRI の向き・環境の回転・トーンマップ

#include "core/Lighting.h"

#include <gtest/gtest.h>

#include <glm/ext/scalar_constants.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

#include <cmath>

namespace {

using ppa3d::core::environmentUv;
using ppa3d::core::toneMapPbrNeutral;
using ppa3d::core::wrapEnvironmentRotation;

constexpr float kTolerance = 1e-5F;
constexpr float kPi = glm::pi<float>();

void expectUv(const glm::vec2& actual, float u_coord, float v_coord)
{
    EXPECT_NEAR(actual.x, u_coord, kTolerance);
    EXPECT_NEAR(actual.y, v_coord, kTolerance);
}

} // namespace

TEST(LightingTest, UniformEnvironmentIsValid)
{
    const ppa3d::core::EnvironmentImage image = ppa3d::core::makeUniformEnvironment(glm::vec3(0.5F));
    EXPECT_TRUE(ppa3d::core::isValid(image));
    for (const glm::vec3& pixel : image.pixels) {
        EXPECT_EQ(pixel, glm::vec3(0.5F));
    }
    EXPECT_FALSE(
        ppa3d::core::isValid(ppa3d::core::EnvironmentImage{.width = 2, .height = 1, .pixels = {}}));
}

TEST(LightingTest, EnvironmentUvFollowsTheEquirectangularLayout)
{
    // 0 行目が真上、中央の列が −Z。左端が +Z で、右へ −X → −Z → +X と回る
    constexpr float kQuarter = 0.25F;
    constexpr float kHalf = 0.5F;
    constexpr float kThreeQuarters = 0.75F;
    expectUv(environmentUv(glm::vec3(0.0F, 0.0F, -1.0F), 0.0F), kHalf, kHalf);
    expectUv(environmentUv(glm::vec3(-1.0F, 0.0F, 0.0F), 0.0F), kQuarter, kHalf);
    expectUv(environmentUv(glm::vec3(1.0F, 0.0F, 0.0F), 0.0F), kThreeQuarters, kHalf);
    EXPECT_NEAR(environmentUv(glm::vec3(0.0F, 1.0F, 0.0F), 0.0F).y, 0.0F, kTolerance);
    EXPECT_NEAR(environmentUv(glm::vec3(0.0F, -1.0F, 0.0F), 0.0F).y, 1.0F, kTolerance);
}

TEST(LightingTest, RotatingTheEnvironmentMovesWhatEachDirectionSees)
{
    // 環境を +Y のまわりに 90° 回すと、−Z（画像の中央）にあった光は −X に移る
    constexpr float kHalf = 0.5F;
    expectUv(environmentUv(glm::vec3(-1.0F, 0.0F, 0.0F), kPi * kHalf), kHalf, kHalf);
    // 1 回りすると元に戻る
    const glm::vec2 turned = environmentUv(glm::vec3(0.6F, 0.0F, -0.8F), 2.0F * kPi);
    const glm::vec2 original = environmentUv(glm::vec3(0.6F, 0.0F, -0.8F), 0.0F);
    EXPECT_NEAR(turned.x, original.x, kTolerance);
}

TEST(LightingTest, RotationWrapsIntoOneTurn)
{
    EXPECT_NEAR(wrapEnvironmentRotation(0.5F), 0.5F, kTolerance);
    EXPECT_NEAR(wrapEnvironmentRotation(kPi), kPi, kTolerance);
    EXPECT_NEAR(wrapEnvironmentRotation(-kPi), kPi, kTolerance);
    constexpr float kTurns = 3.0F;
    EXPECT_NEAR(wrapEnvironmentRotation((2.0F * kPi * kTurns) + 0.5F), 0.5F, 1e-4F);
    EXPECT_NEAR(wrapEnvironmentRotation(-0.5F - (2.0F * kPi)), -0.5F, 1e-4F);
}

TEST(LightingTest, ToneMapKeepsMidtones)
{
    // 0.76 より暗い色は 0.04 下げるだけ（色合いは変わらない）
    const glm::vec3 midtone = toneMapPbrNeutral(glm::vec3(0.5F, 0.3F, 0.2F));
    EXPECT_NEAR(midtone.r, 0.46F, kTolerance);
    EXPECT_NEAR(midtone.g, 0.26F, kTolerance);
    EXPECT_NEAR(midtone.b, 0.16F, kTolerance);
    // 黒は黒のまま
    EXPECT_NEAR(toneMapPbrNeutral(glm::vec3(0.0F)).r, 0.0F, kTolerance);
}

TEST(LightingTest, ToneMapCompressesHighlights)
{
    // 明るい所は 1 を超えず、明るいほど明るい
    float previous = 0.0F;
    for (const float value : {0.8F, 1.0F, 2.0F, 10.0F, 100.0F}) {
        const float mapped = toneMapPbrNeutral(glm::vec3(value)).r;
        EXPECT_LT(mapped, 1.0F) << value;
        EXPECT_GT(mapped, previous) << value;
        previous = mapped;
    }
    // 強い赤は、明るくしても赤が一番強いまま
    const glm::vec3 red = toneMapPbrNeutral(glm::vec3(4.0F, 0.5F, 0.2F));
    EXPECT_GT(red.r, red.g);
    EXPECT_GT(red.g, red.b);
}

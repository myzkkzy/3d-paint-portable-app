#include "core/Camera.h"

#include <glm/ext/matrix_transform.hpp>
#include <glm/mat4x4.hpp>

#include <cmath>

namespace ppa3d::core {

glm::mat4 viewMatrix(const Camera& camera)
{
    return glm::lookAtRH(camera.position, camera.target, camera.up);
}

glm::mat4 projectionMatrix(const Camera& camera, float aspect)
{
    // reverse-Z・遠い面なし：カメラの座標で距離 d（z = −d）の点は、深度 near / d になる。
    // d = near で 1、遠くほど 0 に近づく（ADR-024、ADR-025）
    const float focal = 1.0F / std::tan(camera.verticalFov * 0.5F);
    glm::mat4 projection(0.0F); // glm は列優先：projection[列][行]
    projection[0][0] = focal / aspect;
    projection[1][1] = -focal; // Vulkan の画面は y が下向きなので反転する
    projection[2][3] = -1.0F;  // w = −z = d
    projection[3][2] = camera.nearPlane;
    return projection;
}

glm::mat4 viewProjectionMatrix(const Camera& camera, float aspect)
{
    return projectionMatrix(camera, aspect) * viewMatrix(camera);
}

} // namespace ppa3d::core
